//! 从当前任务的用户地址空间读取 spawn 参数，按名查找 MiniFS 并创建任务。

use crate::abi;
use crate::task;
use alloc::{vec, vec::Vec};
use core::ffi::c_void;

fn copy_arguments(
    space: *mut c_void,
    name_address: usize,
    name_length: usize,
    descriptors_address: usize,
    argc: usize,
) -> Result<Vec<Vec<u8>>, i64> {
    if argc > abi::USER_ARGC_MAX as usize {
        return Err(abi::E2BIG);
    }
    if argc == 0
        || (argc == 1 && descriptors_address != 0)
        || name_length == 0
    {
        return Err(abi::EINVAL);
    }
    if name_length > abi::MINIFS_NAME_BYTES as usize {
        return Err(abi::ENAMETOOLONG);
    }

    let mut name = vec![0u8; name_length];
    task::copy_from_user(space, name_address, &mut name)?;
    if !name.is_ascii() {
        return Err(abi::EINVAL);
    }

    // 程序名放在 argv[0]；其余参数从 a2 指向的 16 字节描述符表读取。
    let mut total = name.len() + 1;
    let mut args = vec![name];

    for index in 1..argc {
        let offset = (index - 1)
            .checked_mul(core::mem::size_of::<abi::oslab_spawn_arg>())
            .ok_or(abi::EOVERFLOW)?;
        let address = descriptors_address
            .checked_add(offset)
            .ok_or(abi::EOVERFLOW)?;

        let mut descriptor = [0u8; core::mem::size_of::<abi::oslab_spawn_arg>()];
        task::copy_from_user(space, address, &mut descriptor)?;

        let pointer =
            u64::from_le_bytes(descriptor[..8].try_into().unwrap()) as usize;
        let length =
            u32::from_le_bytes(descriptor[8..12].try_into().unwrap()) as usize;
        if descriptor[12..].iter().any(|byte| *byte != 0) {
            return Err(abi::EINVAL);
        }
        if length > abi::USER_ARG_BYTES_MAX as usize {
            return Err(abi::ENAMETOOLONG);
        }
        if total + length + 1 > abi::USER_ARG_TOTAL_BYTES_MAX as usize {
            return Err(abi::E2BIG);
        }

        let mut bytes = vec![0u8; length];
        if length != 0 {
            task::copy_from_user(space, pointer, &mut bytes)?;
            if !crate::argv_stack::valid_argument(&bytes) {
                return Err(abi::EINVAL);
            }
        }
        total += length + 1;
        args.push(bytes);
    }

    Ok(args)
}

fn task_error(error: task::Error) -> i64 {
    match error {
        task::Error::Commit(rc) => rc,
        task::Error::IdExhausted => abi::EOVERFLOW,
        _ => abi::ENOMEM,
    }
}

fn load_error(rc: i32) -> i64 {
    match rc {
        -8 => abi::ENOEXEC,
        -22 => abi::E2BIG,
        _ => abi::ENOMEM,
    }
}

pub fn sys_spawn(arguments: [usize; 5]) -> Result<i64, i64> {
    let Some(owner) = task::current_id() else {
        return Err(abi::EPERM);
    };
    let Some(space) = task::address_space(owner) else {
        return Err(abi::EFAULT);
    };

    let [name_address, name_length, descriptors_address, argc, queue] = arguments;
    let queue = queue as u64;
    let args = copy_arguments(
        space,
        name_address,
        name_length,
        descriptors_address,
        argc,
    )?;

    // 先在装载前检查完成队列和前台资格，失败时不用分配新任务资源。
    crate::mq::validate_completion(owner, queue)?;
    if !crate::stdio::owns_stdin(owner) {
        return Err(abi::EBUSY);
    }

    crate::minifs_user::with_root(|fs| {
        let elf = fs
            .lookup(&args[0])
            .map_err(|_| abi::EINVAL)?
            .ok_or(abi::ENOENT)?;

        task::available_id().map_err(task_error)?;

        let slices: Vec<&[u8]> = args.iter().map(Vec::as_slice).collect();
        let program = crate::elf_loader::load(elf, &slices).map_err(load_error)?;

        task::create_transaction(program, |child| {
            if !crate::stdio::owns_stdin(owner) {
                return Err(abi::EBUSY);
            }
            crate::mq::reserve_completion(owner, queue, child)?;
            crate::stdio::change_stdin_owner(child);
            Ok(())
        })
        .map(|child| child as i64)
        .map_err(task_error)
    })
}