//! 单任务槽及任务记录的创建、查询和生命周期管理。

use crate::elf_loader::LoadedProgram;
use crate::runtime::KernelCell;
use core::ffi::c_void;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 任务槽已被占用。
    Full,
    /// 下一个任务号超出有符号 64 位正整数范围。
    IdExhausted,
    /// 嵌套运行任务。
    AlreadyRunning,
    /// 任务不存在或已被回收。
    NotJoinable,
    /// 当前没有可运行的任务。
    NoRunnable,
}

struct Task {
    id: u64,
    program: LoadedProgram,
    running: bool,
    /// 正常退出为 (status, 1)，用户异常为 (负错误码, 2)。
    terminal: Option<(i32, u32)>,
}

struct Slot {
    next_id: u64,
    task: Option<Task>,
}

static SLOT: KernelCell<Slot> = KernelCell::new(Slot {
    next_id: 1,
    task: None,
});

/// 检查任务槽是否可用，返回下一个候选任务号。
/// 只有任务真正创建成功后才递增 next_id，装载失败不浪费任务号。
pub fn available_id() -> Result<u64, Error> {
    SLOT.with(|slot| {
        if slot.task.is_some() {
            return Err(Error::Full);
        }
        if slot.next_id > i64::MAX as u64 {
            return Err(Error::IdExhausted);
        }
        Ok(slot.next_id)
    })
}

/// 接管已经装载好的程序，登记为待运行任务。
pub fn create_joinable(program: LoadedProgram) -> Result<u64, Error> {
    let id = match available_id() {
        Ok(id) => id,
        Err(err) => {
            // 任务尚未进入任务表，由创建者负责回收程序占用的页。
            let _ = program.release();
            return Err(err);
        }
    };

    SLOT.with(|slot| {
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

/// 返回正在用户态执行或触发系统调用的任务号；内核未执行任务时返回 None。
pub fn current_id() -> Option<u64> {
    SLOT.with(|slot| {
        let task = slot.task.as_ref()?;
        task.running.then_some(task.id)
    })
}

/// 按任务号借出任务地址空间句柄；任务不存在或已被回收时返回 None。
pub fn address_space(id: u64) -> Option<*mut c_void> {
    SLOT.with(|slot| {
        let task = slot.task.as_ref().filter(|task| task.id == id)?;
        Some(task.program.space)
    })
}

/// 运行当前任务直到退出或发生用户异常，把完整结果保存在 terminal 中。
pub fn run() -> Result<(), Error> {
    let (space, entry, initial_sp) = SLOT.with(|slot| {
        let task = slot.task.as_mut().ok_or(Error::NoRunnable)?;
        if task.running {
            return Err(Error::AlreadyRunning);
        }
        if task.terminal.is_some() {
            return Err(Error::NoRunnable);
        }

        task.running = true;
        Ok((
            task.program.space,
            task.program.entry,
            task.program.initial_sp,
        ))
    })?;

    let mut result = crate::lab_api::OslabUserResult {
        status: 0,
        reason: 0,
    };

    let rc = unsafe {
        crate::oslab_space_execute(
            space,
            entry as u64,
            initial_sp as u64,
            &raw mut result,
        )
    };
    assert_eq!(rc, 0, "已经装载好的任务应能进入用户态");

    SLOT.with(|slot| {
        let task = slot.task.as_mut().unwrap();
        task.terminal = Some((result.status as i32, result.reason as u32));
        task.running = false;
    });

    Ok(())
}

/// 等待指定任务结束并回收其地址空间。
pub fn join(id: u64) -> Result<(i32, u32), Error> {
    let finished = SLOT.with(|slot| {
        let task = slot
            .task
            .as_ref()
            .filter(|task| task.id == id)
            .ok_or(Error::NotJoinable)?;
        Ok(task.terminal.is_some())
    })?;

    // 任务尚未结束则同步推进它运行到结束。
    if !finished {
        run()?;
    }

    // 此时已经回到内核页表，可以取走任务并释放其空间。
    let task = SLOT.with(|slot| slot.task.take().unwrap());
    assert_eq!(task.program.release(), 0, "回收任务地址空间失败");

    Ok(task.terminal.unwrap())
}

/// 检查用户态读缓冲区整个范围都有 U 和 R 权限。
/// 返回正错误号：75 表示地址加法溢出，14 表示越界、缺页或不可读。
fn validate_user_read(
    space: *mut core::ffi::c_void,
    address: usize,
    count: usize,
) -> Result<(), i64> {
    if count == 0 {
        return Ok(());
    }

    let Some(end) = address.checked_add(count) else {
        return Err(crate::abi::EOVERFLOW);
    };

    if address < 0x10000 || end > 0x3fffff_0000 {
        return Err(crate::abi::EFAULT);
    }

    let mut page = address & !4095;
    while page < end {
        let mut mapping = crate::lab_api::OslabMapping {
            physical: 0,
            permissions: 0,
            page_bytes: 0,
        };

        let rc = unsafe {
            crate::oslab_space_lookup(
                space,
                page as u64,
                &raw mut mapping,
            )
        };
        if rc != 0 {
            return Err(crate::abi::EFAULT);
        }

        // 必须允许用户访问且允许读取。
        if mapping.permissions & 8 == 0 || mapping.permissions & 1 == 0 {
            return Err(crate::abi::EFAULT);
        }

        page += 4096;
    }

    Ok(())
}

/// 把当前任务用户地址 `address` 起的 `count` 字节写到串口。
/// `fd` 1 或 2 都写串口；成功返回实际字节数，失败返回正错误号。
pub fn write(fd: usize, address: usize, count: usize) -> Result<usize, i64> {
    if fd != 1 && fd != 2 {
        return Err(crate::abi::EBADF);
    }
    if count == 0 {
        return Ok(0);
    }

    let space = SLOT.with(|slot| {
        let task = slot.task.as_ref()?;
        if !task.running {
            return None;
        }
        Some(task.program.space)
    });

    let Some(space) = space else {
        return Err(crate::abi::EFAULT);
    };

    // 先检查完整范围，任何一页不可读都不能先输出前面的字节。
    validate_user_read(space, address, count)?;

    let mut buffer = [0u8; 128];
    let mut done = 0usize;

    while done < count {
        let n = (count - done).min(buffer.len());

        let copied = unsafe {
            crate::oslab_space_copy_in(
                space,
                buffer.as_mut_ptr().cast(),
                (address + done) as u64,
                n as u64,
            )
        };
        if copied != n as i64 {
            return Err(if copied == -(crate::abi::EOVERFLOW as i64) {
                crate::abi::EOVERFLOW
            } else {
                crate::abi::EFAULT
            });
        }

        for &byte in &buffer[..n] {
            crate::oslab_uart_put(byte);
        }

        done += n;
    }

    Ok(count)
}