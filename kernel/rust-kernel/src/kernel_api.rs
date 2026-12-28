//! 将任务层的内部结果转换为 S 态调用接口。

use crate::abi;
use crate::elf_loader;
use crate::task;
use core::ffi::c_void;

use crate::lab_api::OslabArgument as Argument;

fn task_error(error: task::Error) -> i32 {
    match error {
        task::Error::Full => -abi::EAGAIN as i32,
        task::Error::NotJoinable => -abi::ENOENT as i32,
        task::Error::IdExhausted => -abi::EOVERFLOW as i32,
        task::Error::AlreadyRunning | task::Error::NoRunnable => {
            -abi::EBUSY as i32
        }
        task::Error::Commit(errno) => -(errno as i32),
    }
}

fn load_error(error: i32) -> i32 {
    error
}

fn create(file: &[u8], args: &[&[u8]]) -> Result<u64, i32> {
    task::available_id().map_err(task_error)?;
    let program = elf_loader::load(file, args).map_err(load_error)?;
    task::create_joinable(program).map_err(task_error)
}

/// 创建无参数用户任务。失败时把任务号输出清零。
///
/// # Safety
/// 非空 elf 指向调用期间有效、连续可读的文件字节；非空 out_task
/// 指向对齐且可写的 u64。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_create(
    elf: *const u8,
    bytes: u64,
    out_task: *mut u64,
) -> i32 {
    if out_task.is_null() || (out_task as usize) & 7 != 0 {
        return -abi::EINVAL as i32;
    }

    // 后续任何失败都不应让调用者误用旧任务号。
    unsafe {
        out_task.write(0);
    }

    if elf.is_null() || bytes > isize::MAX as u64 {
        return -abi::EINVAL as i32;
    }

    let file = unsafe {
        core::slice::from_raw_parts(elf, bytes as usize)
    };

    match create(file, &[]) {
        Ok(id) => {
            unsafe {
                out_task.write(id);
            }
            0
        }
        Err(rc) => rc,
    }
}

/// 创建带参数用户任务。
/// 参数项数必须为 1 到 32，每项为不含零字节的 UTF-8，长度至多 255 字节。
/// 成功把任务号写入 out_task 并返回 0，失败返回负错误码并清零输出。
///
/// # Safety
/// elf 指向连续可读的文件数据，argv 指向 argc 个参数描述符；
/// 非空参数内容在调用期间保持有效，out_task 指向对齐可写的 u64。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_create_args(
    elf: *const u8,
    bytes: u64,
    argc: u64,
    argv: *const Argument,
    out_task: *mut u64,
) -> i32 {
    if out_task.is_null()
        || (out_task as usize) & 7 != 0
        || elf.is_null()
        || bytes > isize::MAX as u64
        || !(1..=abi::USER_ARGC_MAX as u64).contains(&argc)
        || argv.is_null()
        || (argv as usize) & 7 != 0
    {
        return -abi::EINVAL as i32;
    }

    unsafe {
        out_task.write(0);
    }

    let file = unsafe {
        core::slice::from_raw_parts(elf, bytes as usize)
    };
    let views = unsafe {
        core::slice::from_raw_parts(argv, argc as usize)
    };

    let mut args: [&[u8]; abi::USER_ARGC_MAX as usize] =
        [&[][..]; abi::USER_ARGC_MAX as usize];

    for (index, view) in views.iter().enumerate() {
        if view.length == 0 {
            // 空串允许不提供数据指针，栈上仍会为它写一个零字节。
            continue;
        }
        if view.length > abi::USER_ARG_BYTES_MAX as u64
            || view.bytes.is_null()
        {
            return -abi::EINVAL as i32;
        }
        args[index] = unsafe {
            core::slice::from_raw_parts(
                view.bytes,
                view.length as usize,
            )
        };
    }

    match create(file, &args[..argc as usize]) {
        Ok(id) => {
            unsafe {
                out_task.write(id);
            }
            0
        }
        Err(rc) => rc,
    }
}

/// 借出任务当前使用的地址空间。失败时保留输出原值。
///
/// # Safety
/// 非空 out_space 指向对齐且可写的指针存储。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_address_space(
    task_id: u64,
    out_space: *mut *mut c_void,
) -> i32 {
    if out_space.is_null() || (out_space as usize) & 7 != 0 {
        return -abi::EINVAL as i32;
    }

    let Some(space) = task::address_space(task_id) else {
        return -abi::ENOENT as i32;
    };

    unsafe {
        out_space.write(space);
    }

    0
}

/// 同步运行当前任务到结束。成功返回 0，调度状态冲突返回 -16。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_run() -> i32 {
    task::run().map_or_else(task_error, |_| 0)
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_run_once() -> i32 {
    task::run_once().map_or_else(task_error, |_| 0)
}

/// 等待并回收任务，成功时写入退出状态和原因；失败时保留输出原值。
///
/// # Safety
/// 非空 status 和 reason 指向对齐、可写且互不重叠的四个字节。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_task_join(
    task_id: u64,
    status: *mut i32,
    reason: *mut u32,
) -> i32 {
    if status.is_null() || reason.is_null() {
        return -abi::EINVAL as i32;
    }

    match task::join(task_id) {
        Ok((actual, cause)) => {
            unsafe {
                status.write(actual);
                reason.write(cause);
            }
            0
        }
        Err(error) => task_error(error),
    }
}

/// 把标准输入交给任务 task_id，传 0 撤销指定。
/// 成功返回 0；任务不存在或已退出返回 -ENOENT。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_set_stdin_owner(task_id: u64) -> i32 {
    crate::stdio::set_stdin_owner(task_id)
        .map_or_else(|error| -(error as i32), |_| 0)
}
/// 在 owner 拥有的空队列 queue 上预约就绪任务 child 的退出通知。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_task_bind_completion(
    owner: u64,
    queue: u64,
    child: u64,
) -> i32 {
    if !task::is_live(owner) || !task::is_ready(child) {
        return -abi::EINVAL as i32;
    }
    crate::mq::reserve_completion(owner, queue, child)
        .map_or_else(|error| -(error as i32), |_| 0)
}