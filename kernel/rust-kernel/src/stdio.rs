//! 标准输入归属、暂存字节和 read 系统调用。
//! 时钟中断最多暂存一个字节，真正写入用户内存留给恢复运行的任务完成。

use crate::abi;
use crate::runtime::KernelCell;
use crate::task;

struct Input {
    /// 当前有资格读标准输入的任务号，0 表示暂时没有。
    owner: u64,
    /// 输入权每次真正换人时加一，用来识别已经失效的旧读取请求。
    generation: u64,
    /// 已经收到但还没交给用户的字节。None 表示没有，Some(0) 是有效数据。
    pending: Option<u8>,
}

static INPUT: KernelCell<Input> = KernelCell::new(Input {
    owner: 0,
    generation: 0,
    pending: None,
});

/// 判断 id 当前是否拥有标准输入。
pub(crate) fn owns_stdin(id: u64) -> bool {
    INPUT.with(|input| input.owner == id)
}

/// 改变标准输入归属。真正换人时增加代次，并叫醒原来的读者，
/// 让旧的读取请求能够返回错误而不是一直等待。
pub(crate) fn change_stdin_owner(id: u64) {
    let previous = INPUT.with(|input| {
        let previous = input.owner;

        // 重复指定同一个任务不增加代次。
        if previous == id {
            return None;
        }

        input.owner = id;
        input.generation = input.generation.wrapping_add(1);
        Some(previous)
    });

    if let Some(old) = previous.filter(|old| *old != 0) {
        task::wake_input(old);
    }
}

/// 内核接口：把标准输入交给任务 id，传 0 撤销指定。
pub fn set_stdin_owner(id: u64) -> Result<(), i64> {
    if id != 0 && !task::is_live(id) {
        return Err(abi::ENOENT);
    }

    change_stdin_owner(id);
    Ok(())
}

/// 时钟中断中轮询串口，最多暂存一个字节。
/// 成功唤醒等待输入的前台任务时返回 true。
pub fn poll_stdin() -> bool {
    if !task::has_input_waiters() {
        return false;
    }

    let reader = INPUT.with(|input| {
        // 已有暂存字节时不再读串口，避免覆盖它。
        if input.pending.is_none() {
            let byte = crate::oslab_uart_try_get();
            if byte >= 0 {
                input.pending = Some(byte as u8);
            }
        }

        input.pending.map(|_| input.owner)
    });

    reader.is_some_and(task::wake_input)
}

/// read 系统调用。只接受标准输入 fd=0，并且当前任务必须持有前台输入权。
/// 读到一个字节就返回 1，不补齐也不追加结尾零。
pub fn read_stdin(
    fd: usize,
    address: usize,
    count: usize,
) -> Result<usize, i64> {
    if fd != 0 {
        return Err(abi::EBADF);
    }

    let id = task::current_id().ok_or(abi::EPERM)?;

    // 第一次阻塞前记下归属和代次。醒来后若代次变化，说明输入权曾经转手。
    let (owner, generation) =
        INPUT.with(|input| (input.owner, input.generation));

    if owner != id {
        return Err(abi::EBADF);
    }

    if count == 0 {
        return Ok(0);
    }

    loop {
        // 每次都检查整个目的区，避免先取走按键才发现后面某页不可写。
        let space = task::current_space().ok_or(abi::EPERM)?;
        task::validate_user_write(space, address, count)?;

        // 先取轮询暂存的字节，没有再看一次串口。
        let pending = INPUT.with(|input| input.pending.take());
        let byte = pending.or_else(|| {
            let value = crate::oslab_uart_try_get();
            (value >= 0).then_some(value as u8)
        });

        if let Some(byte) = byte {
            let space = task::current_space().ok_or(abi::EPERM)?;
            task::copy_to_user(space, address, &[byte])
                .expect("刚检查过的用户地址应当可写");
            return Ok(1);
        }

        // 没有字节，先登记等待再切回调度器。
        task::block_input();

        // 醒来后检查输入权是否曾经转手。
        if INPUT.with(|input| input.generation) != generation {
            return Err(abi::EBADF);
        }
    }
}

/// 任务 id 退出时，若仍持有标准输入，则交还给仍有预约的父任务。
pub fn on_task_exit(id: u64) {
    if owns_stdin(id) {
        change_stdin_owner(crate::mq::foreground_parent(id).unwrap_or(0));
    }
}

/// 撤销 owner 为 child 预约的完成通知后，若父任务仍存活则收回输入。
pub fn completion_cancelled(owner: u64, child: u64) {
    if owns_stdin(child) && task::is_live(owner) {
        change_stdin_owner(owner);
    }
}