//! S 态调用者传来内核指针。这里把输入借成切片，再把创建或等待的结果写回去。

use crate::{abi, elf_loader, task};
use crate::lab_api::OslabArgument as Argument;
use crate::mq;

/// 把调度器的 `error` 转成 S 态调用者约定的负错误码。
fn task_error(error: task::Error) -> i32 {
    match error {
        // 没有空槽可在回收后重试，旧任务号则不能用于等待下一次创建的任务。
        task::Error::Full => -abi::EAGAIN as i32,
        task::Error::NotJoinable => -abi::ENOENT as i32,
        task::Error::IdExhausted => -abi::EOVERFLOW as i32,
        task::Error::Commit(e) => -(e as i32),
        task::Error::AlreadyRunning | task::Error::NoRunnable => -abi::EBUSY as i32,
    }
}

/// 将装载器的 `error` 转成负错误码，区分文件格式错误、内存不足、复制失败和参数错误。
fn load_error(error: elf_loader::Error) -> i32 {
    match error {
        // 解析器只需说明无法执行此文件，调用者无需理解每个 ELF 字段的拒绝原因。
        elf_loader::Error::Elf(_) => -abi::ENOEXEC as i32,
        elf_loader::Error::Memory(crate::sv39::Error::NoPage) => -abi::ENOMEM as i32,
        elf_loader::Error::Copy(_) => -abi::EFAULT as i32,
        _ => -abi::EINVAL as i32,
    }
}

/// 从 `file` 中的 ELF 和 `args` 给出的参数装载程序并创建等待 `join` 的任务。
/// 成功返回非零任务号，失败返回对应的负错误码。文件和参数只借用到装载完成。
fn create(file: &[u8], args: &[&[u8]]) -> Result<u64, i32> {
    // 任务槽满时不用先分配页。真正记下任务号要等装载全部成功。
    task::available_id().map_err(task_error)?;
    let program = elf_loader::load(file, args).map_err(load_error)?;
    task::create_joinable(program).map_err(task_error)
}

/// 使用 `elf` 起的 `bytes` 个字节创建无参数任务。成功把任务号写入 `out` 并返回 0。
/// 失败返回负错误码，非空输出位置被清零。`bytes` 不得超过 `isize::MAX`。
///
/// # Safety
/// 非空 `elf` 指向一个分配对象内连续可读的文件数据，在调用期间保持不变。
/// 非空 `out` 指向独立、对齐且可写的 `u64`。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_create(elf: *const u8, bytes: u64, out: *mut u64) -> i32 {
    if out.is_null() {
        return -abi::EINVAL as i32;
    }
    // 先覆盖可能留下的旧任务号，后续任何检查失败都不会让调用者误用旧值。
    unsafe { out.write(0) };
    if elf.is_null() || bytes > isize::MAX as u64 {
        return -abi::EINVAL as i32;
    }
    // 先检查空指针和长度上界，再依照调用者保证的内核缓冲区构造切片。
    let file = unsafe { core::slice::from_raw_parts(elf, bytes as usize) };
    match create(file, &[]) {
        Ok(id) => {
            unsafe { out.write(id) };
            0
        }
        Err(error) => error,
    }
}

/// 从 `elf` 起的 `bytes` 字节装载程序。`argc` 从 1 到 `USER_ARGC_MAX`，包含调用者给的 `argv[0]`。
/// 每项记录字节长度，允许空串。字符串必须为不含零字节的 UTF-8，结尾的零由装载器补入。
/// 成功向 `out` 写入任务号并返回 0，失败返回负错误码且清零非空输出。
///
/// # Safety
/// 非空 `elf` 指向连续的文件数据，非空 `argv` 指向 `argc` 个对齐的记录。每段非空输入须在
/// 一个分配对象内连续可读，调用期间保持不变。非空 `out` 指向独立、对齐且可写的 `u64`。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_create_args(
    elf: *const u8,
    bytes: u64,
    argc: u64,
    argv: *const Argument,
    out: *mut u64,
) -> i32 {
    if out.is_null() {
        return -abi::EINVAL as i32;
    }
    // 先覆盖可能留下的旧任务号，后续任何检查失败都不会让调用者误用旧值。
    unsafe { out.write(0) };
    if elf.is_null()
        || bytes > isize::MAX as u64
        || !(1..=abi::USER_ARGC_MAX as u64).contains(&argc)
        || argv.is_null()
    {
        return -abi::EINVAL as i32;
    }
    // 先检查空指针和长度上界，再依照调用者保证的内核缓冲区构造切片。
    let file = unsafe { core::slice::from_raw_parts(elf, bytes as usize) };
    let views = unsafe { core::slice::from_raw_parts(argv, argc as usize) };
    let mut args = [&[][..]; abi::USER_ARGC_MAX as usize];
    for (index, view) in views.iter().enumerate() {
        // 空参数可以用空指针表示。Rust 的空切片仍要有非空地址，直接沿用上面的 &[]。
        if view.length == 0 {
            continue;
        }
        if view.length > abi::USER_ARG_BYTES_MAX as u64 || view.bytes.is_null() {
            return -abi::EINVAL as i32;
        }
        args[index] = unsafe { core::slice::from_raw_parts(view.bytes, view.length as usize) };
    }
    // 只传入前 argc 项。数组末尾未使用的空切片不能算作额外参数。
    match create(file, &args[..argc as usize]) {
        Ok(id) => {
            unsafe { out.write(id) };
            0
        }
        Err(error) => error,
    }
}

/// 借用任务 `id` 的地址空间。成功向 `out` 写入句柄并返回 0。
/// 空输出返回 `-EINVAL`，任务不存在返回 `-ENOENT`，失败不写入。
///
/// # Safety
/// 非空 `out` 须指向对齐、可写的指针存储。借用者不能销毁空间，任务回收后不得再使用句柄。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_address_space(
    id: u64,
    out: *mut *mut core::ffi::c_void,
) -> i32 {
    if out.is_null() {
        return -abi::EINVAL as i32;
    }
    // 先查到对应任务才写结果。这里的失败约定与创建任务时先清零不同。
    let Some(space) = task::address_space(id) else {
        return -abi::ENOENT as i32;
    };
    unsafe { out.write(space) };
    0
}

/// 让一个任务运行到让出、阻塞、被抢占或退出，回到调用者的栈就返回 0。
/// 调用者仍可以检查待回收任务的内存。调度重入或无任务可运行时返回 `-EBUSY`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_run_once() -> i32 {
    // 一轮成功只说明处理器已经交还，不能据此判断任务已退出。失败由 task_error 转码。
    task::run_once().map_or_else(task_error, |_| 0)
}

/// 持续运行到所有任务结束。成功返回 0，运行重入或没有待运行任务时返回 `-EBUSY`。
/// S 态创建的程序还要等 `join` 取结果并回收。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_run() -> i32 {
    // 调度结果与用户退出状态分别报告。前者在这里转换，后者留给 join。
    task::run().map_or_else(task_error, |_| 0)
}

/// 等待并回收任务 `id`。成功返回 0，把退出状态写入 `status`，把原因写入 `reason`。
/// 原因 1 表示正常退出，原因 2 表示异常，此时状态为 128 加异常码低八位。
/// 指针为空、编号无效或运行失败时返回负错误码，两个输出都保留原值。
///
/// # Safety
/// 非空 `status` 和 `reason` 各指向对齐、可写且互不重叠的四个字节，等待期间保持有效。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_join(id: u64, status: *mut i32, reason: *mut u32) -> i32 {
    if status.is_null() || reason.is_null() {
        return -abi::EINVAL as i32;
    }
    // 等待期间可能运行用户代码。必须在确认两个输出都能接收结果之后才消耗任务。
    let (actual, cause) = match task::join(id) {
        Ok(result) => result,
        Err(e) => return task_error(e),
    };
    unsafe {
        status.write(actual);
        reason.write(cause);
    }
    0
}

/// 把标准输入交给任务 `id`，传 0 撤销指定。真正易主时唤醒仍在等待的旧读者。
/// 成功返回 0，非零编号不属于存活任务时返回 `-ENOENT` 并保留原归属。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_set_stdin_owner(id: u64) -> i32 {
    // stdio 内部用正错误号。跨过 S 态接口时取负，成功分支把空结果映射为 0。
    crate::stdio::set_stdin_owner(id).map_or_else(|error| -(error as i32), |_| 0)
}

/// 在 `owner` 拥有的空队列 `queue` 上预约就绪任务 `child` 的退出通知。这里不改变标准输入归属。
/// 成功返回 0，任务状态不符返回 `-EINVAL`，队列不满足预约条件时返回相应负错误码。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_bind_completion(owner: u64, queue: u64, child: u64) -> i32 {
    // 先确认父任务存活、子任务还在就绪队列，再由消息模块核对队列所有权与可用性。
    if !task::is_live(owner) || task::state_of(child) != Some(task::TaskState::Runnable) {
        return -abi::EINVAL as i32;
    }
    mq::reserve_completion(owner, queue, child).map_or_else(|e| -(e as i32), |_| 0)
}
