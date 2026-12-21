// SPDX-License-Identifier: MIT
#![no_std]

//! 从用户栈取出参数，操作 MiniFS，启动前台任务。
//! 底层调用传地址和长度。上层函数用切片表达同一段内存。

pub use oslab_abi as abi;
pub use oslab_brk as brk;
pub use oslab_mq as mq;
pub use oslab_syscall as basic;

pub type SpawnArg = abi::oslab_spawn_arg;
/// 文件信息，名称只看前 `name_length` 字节，`file_length` 以字节为单位。
pub type FileInfo = abi::oslab_file_info;

#[cfg(target_arch = "riscv64")]
#[inline(always)]
unsafe fn invoke(number: usize, args: [u64; 5]) -> i64 {
    let mut result = args[0];
    unsafe {
        core::arch::asm!(
            "ecall",
            inlateout("a0") result,
            in("a1") args[1], in("a2") args[2], in("a3") args[3],
            in("a4") args[4], in("a5") 0_u64, in("a6") 0_u64,
            in("a7") number,
            options(nostack),
        );
    }
    result as i64
}

#[cfg(not(target_arch = "riscv64"))]
compile_error!("oslab-app requires RV64");

/// 在当前 MiniFS 中建立一个空文件。
///
/// - `name`  遵守 MiniFS 命名规则的文件名，区分大小写，首字符为 ASCII 字母或数字，后面还可有点、下划线和短横线。
/// - `name_length`  名称字节数，1 到 48，不含 NUL。
///
/// 成功返回 0，重名返回 `-17`，没有可用的普通槽返回 `-28`。失败不改文件系统。
///
/// # Safety
/// 保证名称的前 `name_length` 字节在调用期间可读，内容不变。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_file_create(name: *const u8, name_length: u64) -> i64 {
    unsafe { invoke(abi::SYS_FILE_CREATE, [name as u64, name_length, 0, 0, 0]) }
}

/// 删除当前 MiniFS 中的一个文件，保留底层数据槽的偏移和容量。
///
/// - `name`  符合 MiniFS 命名规则的文件名，区分大小写。
/// - `name_length`  名称字节数，1 到 48，不含 NUL。
///
/// 成功返回 0，找不到文件返回 `-2`，其他失败也返回负错误码。
///
/// # Safety
/// 保证名称的前 `name_length` 字节在调用期间可读，内容不变。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_file_delete(name: *const u8, name_length: u64) -> i64 {
    unsafe { invoke(abi::SYS_FILE_DELETE, [name as u64, name_length, 0, 0, 0]) }
}

/// 整文件读取。文件中间的零字节同样复制，不追加字符串结束符。
///
/// - `name`  符合 MiniFS 命名规则的文件名，区分大小写。
/// - `name_length`  名称字节数，1 到 48，不含 NUL。
/// - `buffer`（写出）  用户可写区，成功时写入文件的全部内容。空文件不访问该指针。
/// - `capacity`  目标可容纳的字节数，至少等于实际文件长度。空文件可传 0。
///
/// 成功返回文件字节数。容量不足返回 `-90`，找不到文件返回 `-2`。失败不写入缓冲区。
///
/// # Safety
/// 调用期间保持名称可读，保证输出区能独占写入，不能把实际容量报大。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_file_read(
    name: *const u8,
    name_length: u64,
    buffer: *mut u8,
    capacity: u64,
) -> i64 {
    unsafe {
        invoke(
            abi::SYS_FILE_READ,
            [name as u64, name_length, buffer as u64, capacity, 0],
        )
    }
}

/// 覆盖已有文件的全部内容。较短的新内容会使文件变短。
///
/// - `name`  符合 MiniFS 命名规则的文件名，区分大小写。
/// - `name_length`  名称字节数，1 到 48，不含 NUL。
/// - `buffer`  用户可读区，前 `length` 字节是完整的新内容，允许包含零字节。
/// - `length`  新文件长度，从 0 到该文件的数据槽容量。0 表示清空文件，此时不访问数据指针。
///
/// 成功返回 0。超过槽容量返回 `-27`，不存在返回 `-2`，其他失败也返回负错误码。失败时原长度和内容不变。
///
/// # Safety
/// 调用期间保证名称和所有要写入的字节都可读且不变。长度为 0 时数据指针可为空。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_file_write(
    name: *const u8,
    name_length: u64,
    buffer: *const u8,
    length: u64,
) -> i64 {
    unsafe {
        invoke(
            abi::SYS_FILE_WRITE,
            [name as u64, name_length, buffer as u64, length, 0],
        )
    }
}

/// 选做。从指定的槽开始按槽号递增查找，跳过空槽。
///
/// - `cursor`  首次传 0，之后传上次返回的正数。范围为 0 到当前镜像的文件项数，含两端。
/// - `out`（写出）  一条 56 字节的文件信息。只有返回正数时才写入。
///   检查输出区时，末地址溢出返回 `-75`，不可写返回 `-14`。
///
/// 找到时返回槽号加 1，到末尾返回 0。游标越界返回 `-22`，未挂载返回 `-2`，未实现返回 `-38`。
///
/// # Safety
/// 返回一项时，`out` 须在整个调用期间指向可独占写入的文件信息。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_file_next(cursor: u64, out: *mut FileInfo) -> i64 {
    unsafe { invoke(abi::SYS_FILE_NEXT, [cursor, out as u64, 0, 0, 0]) }
}

/// 选做。按名称查询文件信息，不读文件内容。
///
/// - `name`  符合 MiniFS 命名规则的名称，区分大小写。
/// - `name_length`  名称字节数，1 到 48，不含 NUL。
/// - `out`（写出）  一条 56 字节的文件信息。失败时原样保留。
///   检查输出区时，末地址溢出返回 `-75`，不可写返回 `-14`。
///
/// 成功返回 0。未挂载或找不到文件返回 `-2`，未实现返回 `-38`，其他错误也返回负数。
///
/// # Safety
/// 调用期间须保持名称可读且不变，`out` 指向可独占写入的文件信息。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_file_stat(
    name: *const u8,
    name_length: u64,
    out: *mut FileInfo,
) -> i64 {
    unsafe {
        invoke(
            abi::SYS_FILE_STAT,
            [name as u64, name_length, out as u64, 0, 0],
        )
    }
}

/// 选做。给已有文件改名，保留原槽、长度和内容。
///
/// - `old_name`  原文件名，区分大小写。
/// - `old_length`  原名称字节数，1 到 48，不含 NUL。
/// - `new_name`  新文件名，和原名都须符合 MiniFS 命名规则。
/// - `new_length`  新名称字节数，1 到 48，不含 NUL。
///
/// 成功返回 0，包括将文件改为原名。未挂载或源文件不存在返回 `-2`，目标被其他文件占用返回 `-17`。
/// 未实现返回 `-38`。失败不修改文件系统。
///
/// # Safety
/// 调用期间须保持两段名称字节可读且不变。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_file_rename(
    old_name: *const u8,
    old_length: u64,
    new_name: *const u8,
    new_length: u64,
) -> i64 {
    unsafe {
        invoke(
            abi::SYS_FILE_RENAME,
            [old_name as u64, old_length, new_name as u64, new_length, 0],
        )
    }
}

/// 从 MiniFS 启动前台任务，内核把程序名放到新任务的第 0 个参数。
///
/// - `program_name`  遵守 MiniFS 命名规则的程序名，区分大小写。
/// - `name_length`  程序名的字节数，1 到 48，不含 NUL。
/// - `arguments`  只传额外的 `argc - 1` 项，每项占 16 字节，按 8 字节对齐，保留字段填 0。仅有程序名时必须传空指针。
///   每项为 0 到 255 字节的 UTF-8，不含 NUL。空串不读内容指针。
/// - `argc`  总项数，1 到 32，包含程序名。所有字符串算上各自的末尾 NUL 总计不超过 4096 字节。
/// - `completion_queue_id`  调用者创建、尚未预约的空队列的完整编号，用来接收退出通知。
///
/// 调用者拥有标准输入，且没有未解除的前台关联。
///
/// 成功返回子任务的正编号，输入转交给它。失败返回负错误码，不转交输入也不占用队列。
///
/// # Safety
/// 调用期间保持名称、描述符和正文可读且不变。返回后可复用它们。
/// 检查错误返回的用例只传地址数值，让内核验证。不可从无效地址构造 Rust 引用。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_spawn(
    program_name: *const u8,
    name_length: u64,
    arguments: *const SpawnArg,
    argc: u64,
    completion_queue_id: u64,
) -> i64 {
    unsafe {
        invoke(
            abi::SYS_SPAWN,
            [
                program_name as u64,
                name_length,
                arguments as u64,
                argc,
                completion_queue_id,
            ],
        )
    }
}

/// 检查一个字节切片能否作为 MiniFS 文件名。
///
/// - `name`  长度为 1 到 48 字节，不含 NUL。首字节为 ASCII 字母或数字，后面还允许点、下划线和短横线。
///
/// 满足命名规则返回 `true`，不检查该文件是否存在。文件名区分大小写。
pub fn valid_file_name(name: &[u8]) -> bool {
    !name.is_empty()
        && name.len() <= abi::MINIFS_NAME_BYTES as usize
        && name.iter().enumerate().all(|(index, byte)| {
            byte.is_ascii_alphanumeric() || (index > 0 && matches!(byte, b'.' | b'_' | b'-'))
        })
}

/// 把整个切片写到标准输出，遇到部分写入时尝试发送剩下的字节。
///
/// - `bytes`  按切片长度输出，允许空切片和零字节，不追加换行。
///
/// 全部写完或切片为空时返回 `true`。无法继续时返回 `false`，已发出的内容不会撤回。
pub fn write_all(mut bytes: &[u8]) -> bool {
    while !bytes.is_empty() {
        let written = unsafe { basic::oslab_rust_sys_write(1, bytes.as_ptr(), bytes.len() as u64) };
        if written <= 0 || written as usize > bytes.len() {
            return false;
        }
        bytes = &bytes[written as usize..];
    }
    true
}

/// 在当前 MiniFS 中建立空文件。
///
/// - `name`  1 到 48 字节，不含 NUL，字符规则见 [`valid_file_name`]。
///
/// 成功返回 0，重名返回 `-17`，没有空闲普通槽返回 `-28`。其他错误也返回负数。
pub fn file_create(name: &[u8]) -> i64 {
    unsafe { oslab_rust_sys_file_create(name.as_ptr(), name.len() as u64) }
}

/// 删除当前 MiniFS 中的文件。
///
/// - `name`  1 到 48 字节，不含 NUL，字符规则见 [`valid_file_name`]。
///
/// 成功返回 0，找不到文件返回 `-2`，其他错误也返回负数。
pub fn file_delete(name: &[u8]) -> i64 {
    unsafe { oslab_rust_sys_file_delete(name.as_ptr(), name.len() as u64) }
}

/// 把整个文件读入切片。写入的内容不附加末尾 NUL。
///
/// - `name`  1 到 48 字节，不含 NUL，字符规则见 [`valid_file_name`]。
/// - `buffer`（写出）  可写切片，至少与文件一样长。空文件可以传空切片。
///
/// 成功返回实际字节数。空间不足返回 `-90`，找不到文件返回 `-2`。失败时切片内容不变。
pub fn file_read(name: &[u8], buffer: &mut [u8]) -> i64 {
    unsafe {
        oslab_rust_sys_file_read(
            name.as_ptr(),
            name.len() as u64,
            buffer.as_mut_ptr(),
            buffer.len() as u64,
        )
    }
}

/// 整段覆盖已有文件。写入较短的数据会使文件变短。
///
/// - `name`  1 到 48 字节，不含 NUL，字符规则见 [`valid_file_name`]。
/// - `data`  新的全部内容，从空切片到文件槽的实际容量。空切片清空文件，零字节也按普通数据保存。
///
/// 成功返回 0。超过容量返回 `-27`，找不到文件返回 `-2`。失败返回负错误码，原长度和内容不变。
pub fn file_write(name: &[u8], data: &[u8]) -> i64 {
    unsafe {
        oslab_rust_sys_file_write(
            name.as_ptr(),
            name.len() as u64,
            data.as_ptr(),
            data.len() as u64,
        )
    }
}

/// 从 `cursor` 指定的槽开始找下一个文件。首次传 0，之后传上次的正返回值。
///
/// 找到时把信息写入 `out` 并返回槽号加 1。到末尾返回 0，游标超出项数返回 `-22`。
/// 返回 0 或负错误码时，`out` 不变。
pub fn file_next(cursor: u64, out: &mut FileInfo) -> i64 {
    unsafe { oslab_rust_sys_file_next(cursor, out) }
}

/// 查询 `name` 所指文件的名称和实际字节数。名称须为 1 到 48 字节，规则见 [`valid_file_name`]。
/// 成功时把信息写入 `out` 并返回 0，文件不存在返回 `-2`。失败时 `out` 不变。
pub fn file_stat(name: &[u8], out: &mut FileInfo) -> i64 {
    unsafe { oslab_rust_sys_file_stat(name.as_ptr(), name.len() as u64, out) }
}

/// 把 `old_name` 改成 `new_name`。两个名称均为 1 到 48 字节，规则见 [`valid_file_name`]。
/// 成功返回 0，源文件不存在返回 `-2`，目标已被其他文件占用返回 `-17`，失败不改名。
pub fn file_rename(old_name: &[u8], new_name: &[u8]) -> i64 {
    unsafe {
        oslab_rust_sys_file_rename(
            old_name.as_ptr(),
            old_name.len() as u64,
            new_name.as_ptr(),
            new_name.len() as u64,
        )
    }
}

/// 为一项额外参数填写地址、长度和保留字段，不复制正文。
///
/// - `bytes`  交给内核的参数应为 0 到 255 字节的 UTF-8，不含 NUL。空串有效。
///
/// 长度能放进 `u32` 就返回 `Some(描述符)`，否则返回 `None`。这里只检查长度能否表示，其余条件由内核检查。
///
/// 描述符不会延长切片的生命周期，直到 [`spawn`] 返回都要保留原字节。
pub fn spawn_argument(bytes: &[u8]) -> Option<SpawnArg> {
    let length = u32::try_from(bytes.len()).ok()?;
    Some(SpawnArg {
        bytes: bytes.as_ptr() as u64,
        length,
        reserved_zero: 0,
    })
}

/// 按 MiniFS 名称启动一个前台程序。
///
/// - `program_name`  1 到 48 字节，不含 NUL，字符规则见 [`valid_file_name`]。
/// - `arguments`  0 到 31 个额外描述符，从第 1 个参数开始，程序名由内核补到第 0 项。
///   使用 [`spawn_argument`] 构造，每项最多 255 字节。程序名和正文算上各自的 NUL 合计至多 4096 字节。
/// - `completion_queue_id`  调用者创建、尚未预约的空队列的完整编号。
///
/// 调用者持有标准输入且没有未解除的前台关联。所有描述符所指内容须一直保留到返回。
///
/// 成功返回正任务号，失败返回负错误码。没有额外参数时传 `&[]`，库会向内核传空指针和总项数 1。
pub fn spawn(program_name: &[u8], arguments: &[SpawnArg], completion_queue_id: u64) -> i64 {
    let argument_pointer = if arguments.is_empty() {
        core::ptr::null()
    } else {
        arguments.as_ptr()
    };
    unsafe {
        oslab_rust_sys_spawn(
            program_name.as_ptr(),
            program_name.len() as u64,
            argument_pointer,
            arguments.len() as u64 + 1,
            completion_queue_id,
        )
    }
}

/// 计算 C 字符串的正文长度。
///
/// - `string`  指向以 NUL 结尾的可读字节串，允许首字节就是 NUL。
///
/// 第一个 NUL 之前的字节数，空串为 0。
///
/// # Safety
/// 从非空指针开始直到首个 NUL 必须位于同一段已分配且可读的内存中。
pub unsafe fn cstr_len(string: *const u8) -> usize {
    let mut length = 0;
    while unsafe { *string.add(length) } != 0 {
        length += 1;
    }
    length
}

/// 把 C 字符串借成一个字节切片，不做 UTF-8 转换。
///
/// - `string`  非空且以 NUL 结尾。允许空串。
///
/// 返回首个 NUL 之前的字节，长度等于 [`cstr_len`] 的结果。
///
/// # Safety
/// 满足 [`cstr_len`] 的要求。返回切片使用期间，原字符串保持有效且不能改写。
pub unsafe fn cstr_bytes<'a>(string: *const u8) -> &'a [u8] {
    unsafe { core::slice::from_raw_parts(string, cstr_len(string)) }
}

/// 按序号借用用户程序的一个启动参数。
///
/// - `argc`  启动时收到的实际项数。直接创建的无参任务为 0，带参任务为 1 到 32。
/// - `argv`  对应的字符串指针数组，每一项指向以 NUL 结尾的字节串。
/// - `index`  从 0 开始，小于 `argc`。有程序名时，它在第 0 项。
///
/// 成功返回不含末尾 NUL 的切片，空串为 `Some(&[])`。越界返回 `None`，不读数组。
///
/// # Safety
/// 确保数组中有 `argc` 个有效指针。被借用的内容在切片的整个生命周期内保持可读且不被修改。
pub unsafe fn argv_bytes<'a>(
    argc: usize,
    argv: *const *const u8,
    index: usize,
) -> Option<&'a [u8]> {
    if index >= argc {
        return None;
    }
    let pointer = unsafe { *argv.add(index) };
    Some(unsafe { cstr_bytes(pointer) })
}

/// 为 `no_std`、`no_main` 程序生成唯一的入口 `_start`。
/// `$main` 是应用函数的路径。函数接收 `argc: usize` 和 `argv: *const *const u8`，返回 `i32`。本宏只在一个模块中展开一次。
///
/// 入口将 a0、a1 原样传给应用。应用返回后用 `exit` 提交退出值，内核只保留低 8 位。
#[macro_export]
macro_rules! rust_app_entry {
    ($main:path) => {
        /// 接收内核放在用户初始栈上的参数，调用入口宏指定的应用函数。
        ///
        /// - `argc`  参数项数，0 表示无参数，有参数时为 1 到 32，包含第 0 项。
        /// - `argv`  指向本任务参数指针数组的首项。前 `argc` 项指向以零结尾的 UTF-8 字符串，随后一项为空指针。
        ///
        /// 应用返回后执行 `exit`，入口本身不返回。
        #[unsafe(no_mangle)]
        pub extern "C" fn _start(argc: usize, argv: *const *const u8) -> ! {
            let status: i32 = $main(argc, argv);
            unsafe { $crate::basic::oslab_rust_sys_exit(status) }
        }
    };
}
