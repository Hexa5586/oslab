//! S 态调用者传来内核指针。这里把输入借成切片，再把创建或等待的结果写回去。

use crate::{abi, elf_loader, task};

/// 把调度器的 `error` 转成 S 态调用者约定的负错误码。
fn task_error(error: task::Error) -> i32 {
    match error {
        // 没有空槽可在回收后重试，旧任务号则不能用于等待下一次创建的任务。
        task::Error::Full => -abi::EAGAIN as i32,
        task::Error::NotJoinable => -abi::ENOENT as i32,
        task::Error::IdExhausted => -abi::EOVERFLOW as i32,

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

/// 从 `file` 中的 ELF 装载无参数程序并创建等待 `join` 的任务。
/// 成功返回非零任务号，失败返回对应的负错误码。文件只借用到装载完成。
fn create(file: &[u8]) -> Result<u64, i32> {
    // 任务槽满时不用先分配页。真正记下任务号要等装载全部成功。
    task::available_id().map_err(task_error)?;
    let program = elf_loader::load(file).map_err(load_error)?;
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
    match create(file) {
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

/// 让唯一任务运行到让出或退出，回到调用者的栈就返回 0。
/// 调用者仍可以检查待回收任务的内存。调度重入或无任务可运行时返回 `-EBUSY`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_run_once() -> i32 {
    // 一轮成功只说明处理器已经交还，不能据此判断任务已退出。失败由 task_error 转码。
    task::run_once().map_or_else(task_error, |_| 0)
}

/// 持续运行到程序结束。成功返回 0，运行重入或没有待运行任务时返回 `-EBUSY`。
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
