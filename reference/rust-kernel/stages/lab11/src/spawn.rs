//! 用 cat notes 对照寄存器。a0 和 a1 描述文件名 cat，a2 指向 notes 的描述符，
//! a3 是参数总数 2。孩子运行前还要把它的退出结果预约到 a4 指定的队列里。

use crate::{abi, elf_loader, mq, minifs_user, stdio, task, trap::TrapFrame, user_copy};
use alloc::vec::Vec;

/// 从父任务的陷阱帧 `frame` 读取 a0 到 a3，按程序名、额外参数的顺序返回内核持有的字节数组。
/// 这里不为参数补结尾 NUL。个数或总长超限返回 `E2BIG`，单项超长返回 `ENAMETOOLONG`，
/// 格式错误返回 `EINVAL`，地址错误使用用户复制层的错误号。失败时已复制的临时数组自动释放。
fn arguments(frame: &TrapFrame) -> Result<Vec<Vec<u8>>, i64> {
    let argc = frame.x[13];
    let length = frame.x[11];
    // argc 包括程序名，范围是 1 到 32。只有程序名时，没有额外参数描述符，a2 必须是 0。
    if argc > abi::USER_ARGC_MAX as usize {
        return Err(abi::E2BIG);
    }
    if argc == 0 || argc == 1 && frame.x[12] != 0 || length == 0 {
        return Err(abi::EINVAL);
    }
    if length > abi::MINIFS_NAME_BYTES as usize {
        return Err(abi::ENAMETOOLONG);
    }
    task::with_current_space(|space| {
        // a0 指向名称正文，a1 是字节数。先排除非 ASCII 字节，剩余名称规则留给 MiniFS 查找时检查。
        let mut name = alloc::vec![0; length];
        user_copy::copy_in(space, frame.x[10], &mut name).map_err(user_copy::Error::errno)?;
        if !name.is_ascii() {
            return Err(abi::EINVAL);
        }

        // 实际写栈时才补 NUL。检查总长时就得把每一个 NUL 计入 4096 字节。
        let mut total = name.len() + 1;
        let mut args = alloc::vec![name];
        for index in 1..argc {
            // argv[0] 就是文件名。余下的参数各用 16 字节，依次是地址、长度和保留字段。
            let address = frame.x[12]
                .checked_add((index - 1) * 16)
                .ok_or(abi::EOVERFLOW)?;
            // 描述符本身也是用户数据，先检查并复制完整 16 字节，再按小端序拆出两个整数和保留区。
            let mut descriptor = [0; 16];
            user_copy::copy_in(space, address, &mut descriptor)
                .map_err(user_copy::Error::errno)?;
            let pointer = u64::from_le_bytes(descriptor[..8].try_into().unwrap()) as usize;
            let length = u32::from_le_bytes(descriptor[8..12].try_into().unwrap()) as usize;
            if descriptor[12..].iter().any(|b| *b != 0) {
                return Err(abi::EINVAL);
            }
            // 单项最多 255 字节，在分配内核缓冲区前先核对单项和总量上限。
            if length > abi::USER_ARG_BYTES_MAX as usize {
                return Err(abi::ENAMETOOLONG);
            }
            if total + length + 1 > abi::USER_ARG_TOTAL_BYTES_MAX as usize {
                return Err(abi::E2BIG);
            }
            // 描述符中还包含另一个用户地址。取出正文后按 UTF-8 检查，允许空串，拒绝内嵌 NUL。
            let mut bytes = alloc::vec![0; length];
            user_copy::copy_in(space, pointer, &mut bytes).map_err(user_copy::Error::errno)?;
            if !crate::argv_stack::valid_argument(&bytes) {
                return Err(abi::EINVAL);
            }
            total += length + 1;
            args.push(bytes);
        }
        Ok(args)
    })
}

/// 按 `frame` 中的程序名和参数创建前台子任务，并为其预约 a4 指定的完成队列。
/// 成功返回正的子任务号。身份、参数、队列、文件、ELF 或任务资源检查失败时返回正错误号。
/// 失败不发布新任务，也不改变父任务的前台资格。
pub(crate) fn spawn(frame: &TrapFrame) -> Result<u64, i64> {
    // 所有者取自当前任务。预先检查参数、队列和前台资格，只有当前读者才有权移交标准输入。
    let owner = task::current_id().ok_or(abi::EPERM)?;
    let args = arguments(frame)?;
    let queue = frame.x[14] as u64;
    mq::validate_completion(owner, queue)?;
    if !stdio::owns_stdin(owner) {
        return Err(abi::EBUSY);
    }
    // 查到的 ELF 是镜像里的借用。装载器把程序段复制进独立用户页，孩子运行时无需继续借用根。
    minifs_user::with_root(|fs| {
        let elf = fs
            .lookup(&args[0])
            .map_err(|_| abi::EINVAL)?
            .ok_or(abi::ENOENT)?;
        // 先查可用槽和下一个任务号，不占用编号。任务号耗尽报告溢出，槽用尽则报告资源不足。
        task::available_id().map_err(|e| {
            if e == task::Error::IdExhausted {
                abi::EOVERFLOW
            } else {
                abi::ENOMEM
            }
        })?;
        // args 持有每个字符串的实际存储，装载器只需临时借用各段字节来填写孩子的用户栈。
        let slices: Vec<&[u8]> = args.iter().map(Vec::as_slice).collect();
        let program = elf_loader::load(elf, &slices).map_err(|e| match e {
            elf_loader::Error::Elf(_) => abi::ENOEXEC,
            elf_loader::Error::Arguments => abi::E2BIG,
            _ => abi::ENOMEM,
        })?;

        // 队列预约失败时，create_transaction 会回收还没入队的程序。
        // 只要预约成功，交出输入和把任务放进就绪队列都不会再失败。
        task::create_transaction(program, |child| {
            mq::reserve_completion(owner, queue, child)?;
            stdio::change_stdin_owner(child);
            Ok(())
        })
        // 保留回调返回的具体队列错误，任务层的其他错误换成用户接口约定的错误号。
        .map_err(|e| match e {
            task::Error::Commit(errno) => errno,
            task::Error::IdExhausted => abi::EOVERFLOW,
            _ => abi::ENOMEM,
        })
    })
}
