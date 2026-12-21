//! 一个程序运行到结束。退出时记下结果，join 时才把它用过的页归还。

use crate::{elf_loader::LoadedProgram, runtime::KernelCell, sv39::Space};

/// 创建、运行或等待任务时可能遇到的错误。`kernel_api` 将其转换为 S 态接口的负错误码。
#[derive(Clone, Copy, Debug)]
pub enum Error {
    /// 没有空槽。尚未被回收的退出任务仍占着位置。
    Full,
    /// 下一个编号超出有符号 64 位正整数范围，避免和错误码混淆。
    IdExhausted,
    /// 试图嵌套运行，可能覆盖调用者仍在使用的现场。
    AlreadyRunning,
    /// 找不到这个任务号，可能未创建，也可能已经回收。
    NotJoinable,
    /// 开始运行时没有可执行的任务。
    NoRunnable,
}

/// 一次成功创建所拥有的程序和执行状态。任务交出处理器后，记录仍保留到最终回收。
struct Task {
    /// 本次启动内从 1 开始分配的身份编号，复用槽时会换新号。
    id: u64,
    /// 任务拥有的私有地址空间和初次进入 U 态时所需的寄存器值。
    program: LoadedProgram,
    /// 当前是否正在执行这个用户程序或它触发的内核调用。
    running: bool,
    /// 退出时保存给 `join` 的状态和原因。正常退出原因为 1，用户异常为 2，运行中为 `None`。
    /// 本阶段沿用同步执行的结果，任务触发同步异常时状态为 `-EFAULT`。
    terminal: Option<(i32, u32)>,
}

/// 唯一任务槽和随内核保留的状态。取走任务时保留下一个可分配编号。
struct Slot {
    /// 下一次创建成功要发的任务号。只递增，不随任务回收而回退。
    next_id: u64,
    /// `None` 表示可创建。即使任务已经退出，回收前这里仍为 `Some`。
    task: Option<Task>,
}

/// 单核的任务存储。只在 `with` 闭包内借用，进入用户态前必须归还，系统调用还会用到它。
static SLOT: KernelCell<Slot> = KernelCell::new(Slot {
    next_id: 1,
    task: None,
});

/// 检查空槽，返回可用的候选任务号。没有空槽报 `Full`，编号用尽报 `IdExhausted`。
/// 空槽可以复用，任务号只发一次。直到创建成功才递增计数，装载失败不会浪费编号。
pub fn available_id() -> Result<u64, Error> {
    SLOT.with(|slot| {
        if slot.task.is_some() {
            return Err(Error::Full);
        }
        // 任务号将作为有符号返回值使用，高位不能占用。
        if slot.next_id > i64::MAX as u64 {
            return Err(Error::IdExhausted);
        }
        Ok(slot.next_id)
    })
}

/// 接管已装载的 `program`，成功返回非零任务号。退出后保留结果，等待 `join` 取走。
/// 槽满或编号用尽时释放程序资源并返回相应错误。
pub fn create_joinable(program: LoadedProgram) -> Result<u64, Error> {
    let id = match available_id() {
        Ok(id) => id,
        Err(e) => {
            // 所有权还没交给任务槽，须由创建者收回程序页和页表。
            program.release().expect("回收未能启动的程序");
            return Err(e);
        }
    };
    SLOT.with(|slot| {
        // 确认可以创建之后才占用槽。成功记录任务后再消耗这个编号。
        slot.task = Some(Task {
            id,
            program,
            running: false,
            terminal: None,
        });
        slot.next_id += 1;
    });
    Ok(id)
}

/// 返回此刻持有处理器的任务号。尚未开始运行或已回到内核调用者时返回 `None`。
pub fn current_id() -> Option<u64> {
    SLOT.with(|slot| {
        let task = slot.task.as_ref()?;
        // 存在任务记录也可能只是等着启动或回收。只有运行中才代表当前任务。
        task.running.then_some(task.id)
    })
}

/// 按任务号 `id` 借出 S 态地址空间句柄。查无此号时返回 `None`。
/// 可以在退出后、回收前检查程序最后写的内容。借用者不能销毁空间，任务回收后句柄立即失效。
pub fn address_space(id: u64) -> Option<*mut core::ffi::c_void> {
    SLOT.with(|slot| {
        let task = slot.task.as_mut().filter(|t| t.id == id)?;
        // 取 Box 所指对象的地址。外层任务记录仍持有它，裸指针不会延长生命周期。
        Some((&raw mut *task.program.space).cast())
    })
}

/// 让 `action` 只读访问当前任务的地址空间，返回闭包的结果。
/// 只能在任务运行中调用，闭包完成前不得换栈或再次借用任务表。
pub fn with_current_space<T>(action: impl FnOnce(&Space) -> T) -> T {
    SLOT.with(|slot| {
        let task = slot.task.as_ref().expect("用户程序已经装好");
        assert!(task.running);
        // 只把空间借给本次操作，访问用户页时不必转移任务所有权。
        action(&task.program.space)
    })
}

/// 同步执行唯一的任务到结束，保存状态和原因后返回 `Ok(())`。
/// 空槽或任务已退出报 `NoRunnable`，重入报 `AlreadyRunning`。
pub fn run() -> Result<(), Error> {
    let (root, entry, sp) = SLOT.with(|slot| {
        let task = slot.task.as_mut().ok_or(Error::NoRunnable)?;
        if task.running {
            return Err(Error::AlreadyRunning);
        }
        if task.terminal.is_some() {
            return Err(Error::NoRunnable);
        }
        // 先标记为运行中，以便系统调用能找到本任务的地址空间。
        task.running = true;
        // 进入用户态前只带走这三个值。处理 write 时还要重新借用任务槽。
        let p = &task.program;
        Ok((p.space.root, p.entry, p.initial_sp))
    })?;

    let mut result = crate::lab_api::OslabUserResult {
        status: 0,
        reason: 0,
    };
    // 任务仍持有根表，result 在内核栈上。执行完毕时已经换回原来的页表。
    let rc = unsafe { crate::user_entry::execute_root(root, entry, sp, &mut result) };
    assert_eq!(rc, 0, "装载好的程序应能进入用户态");

    SLOT.with(|slot| {
        let task = slot.task.as_mut().unwrap();
        // 即使用户执行失败也已结束本次任务，把原因和状态一并留给 join。
        task.terminal = Some((result.status as i32, result.reason as u32));
        task.running = false;
    });
    Ok(())
}

/// 等待任务 `id` 并回收它，成功返回状态和原因。可以在创建后直接等待，会先运行尚未退出的程序。
/// 未知或已回收的编号报 `NotJoinable`，无法继续运行时将调度错误交给调用者。
pub fn join(id: u64) -> Result<(i32, u32), Error> {
    // 先核对编号，防止用已回收任务的旧号意外启动新程序。
    let finished = SLOT.with(|slot| {
        let task = slot
            .task
            .as_ref()
            .filter(|t| t.id == id)
            .ok_or(Error::NotJoinable)?;
        Ok(task.terminal.is_some())
    })?;
    if !finished {
        run()?;
    }
    // 取走整个任务，留下空槽和递增后的编号。此时已经切回内核页表。
    let task = SLOT.with(|slot| slot.task.take().unwrap());
    task.program.release().expect("换回内核页表后回收用户空间");

    Ok(task.terminal.unwrap())
}

/// 把用户地址 `address` 起的 `count` 字节写到标准输出或标准错误，`fd` 分别为 1 或 2。
/// 成功返回字节数。描述符无效返回 `EBADF`，读取用户内存失败返回对应正错误号。
pub fn write(fd: usize, address: usize, count: usize) -> Result<usize, i64> {
    if fd != 1 && fd != 2 {
        return Err(crate::abi::EBADF);
    }
    with_current_space(|space| {
        // 先核对完整源区间。后一页无效时，前一页的内容也不能先发出去。
        crate::user_copy::validate(
            space,
            address,
            count,
            crate::user_copy::Direction::ReadFromUser,
        )
        .map_err(crate::user_copy::Error::errno)?;
        // 用固定容量的内核数组分批中转，最后一批可能不足 128 字节。
        let mut buffer = [0u8; 128];
        let mut done = 0;
        while done < count {
            let n = (count - done).min(buffer.len());
            crate::user_copy::copy_in(space, address + done, &mut buffer[..n])
                .map_err(crate::user_copy::Error::errno)?;
            crate::uart::write(&buffer[..n]);
            done += n;
        }
        Ok(count)
    })
}
