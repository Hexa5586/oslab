//! C 调用者只保存句柄。建好地址空间后把 Box 的地址交出去，销毁成功后再取回 Box。

use crate::{
    lab_api::OslabMapping as Mapping,
    physical_pages as pages,
    sv39::{activate_boot, Error, Permissions, Space},
    user_copy,
};
use alloc::boxed::Box;
use core::ffi::c_void;

/// 将页表操作返回的 `e` 换成 C 接口的负错误码。
/// 可预期的缺页、冲突、内存不足分别报告，表结构和分配器内部异常统一返回 -5。
pub(crate) fn error(e: Error) -> i32 {
    // 根据错误含义区分调用者能处理的条件。没有物理页和虚拟地址缺项是两种情况。
    match e {
        Error::NoPage => -12,
        Error::NotMapped => -2,
        Error::AlreadyMapped => -17,
        Error::ActiveRoot => -16,
        Error::WrongOwner => -1,
        Error::ForeignTable | Error::Allocator(_) => -5,
        _ => -22,
    }
}

/// 把用户复制错误 `e` 翻译成负错误码。地址溢出返回 -75，无法访问用户区返回 -14，
/// 已经验证成功的映射在复制途中失效则返回 -5。
fn copy_error(e: user_copy::Error) -> i32 {
    // 这里直接返回负数，与系统调用内部先传递正 errno 的写法分开。
    match e {
        user_copy::Error::Overflow => -75,
        user_copy::Error::Fault => -14,
        user_copy::Error::Internal => -5,
    }
}

/// 把句柄临时借成一个可修改的 Space。
/// `handle` 是创建空间时交出的指针。空句柄返回 -22，其余返回生命周期为 `'a` 的可变引用。
///
/// # Safety
/// 非空指针必须对齐并确实来自有效的空间对象。裸指针本身不记录 `'a` 的长短。
/// 调用者保证返回的引用在使用期间独占。这段时间不得释放或移动对象。
unsafe fn object<'a>(handle: *mut c_void) -> Result<&'a mut Space, i32> {
    // 空地址可以转为参数错误。非空指针是否仍指向有效空间，要由调用者保证。
    unsafe { handle.cast::<Space>().as_mut().ok_or(-22) }
}

/// 让闭包自己决定返回值。例如 brk 要返回一个地址。
/// 对 `handle` 所指的空间执行一次 `action`，将结果原样包在 `Ok` 中。
/// 空句柄返回 `Err(-22)`，不会调用闭包。
///
/// # Safety
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。
pub(crate) unsafe fn with_space_mut<T>(
    handle: *mut c_void,
    action: impl FnOnce(&mut Space) -> T,
) -> Result<T, i32> {
    // 句柄检查成功才调用闭包，空间的可变借用限定在这一次操作内。
    unsafe { object(handle) }.map(action)
}

/// 需要返回错误码的操作走这里。成功传回 0。
/// 对 `handle` 指向的空间执行 `action`。空句柄返回 -22，闭包失败返回其给出的负错误码。
///
/// # Safety
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。
pub(crate) unsafe fn apply(
    handle: *mut c_void,
    action: impl FnOnce(&mut Space) -> Result<(), i32>,
) -> i32 {
    // 句柄无效时 and_then 不执行 action。最后只把成功的空元组换成接口规定的 0。
    unsafe { object(handle) }
        .and_then(action)
        .map_or_else(|e| e, |_| 0)
}

/// 在输出位置写下新空间的句柄。
/// `out` 指向接收句柄的变量。成功返回 0，调用者负责以后销毁这个空间。
/// 空指针返回 -22，建表失败返回负错误码。失败时保留原输出。
///
/// # Safety
/// 非空的输出指针必须对齐、可写，且不与空间对象重叠。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_create(out: *mut *mut c_void) -> i32 {
    if out.is_null() {
        return -22;
    }
    match Space::new(None) {
        Ok(object) => {
            // into_raw 交出指针并停止自动释放。只有销毁成功才能用 from_raw 收回一次。
            unsafe { out.write(Box::into_raw(object).cast()) };
            0
        }
        Err(e) => error(e),
    }
}

/// 把调用者的物理页交给空间。建表失败时还回原来的页。
/// 将 `pa` 指定的普通物理页映到 `handle` 所指空间的用户虚拟页首 `va`，保留原数据。
/// `flags` 使用接口的 R、W、X、U 位。成功返回 0，非法参数或归属不符返回 -22，
/// 地址已占用返回 -17，建表所需物理页不足返回 -12。
///
/// # Safety
/// `pa` 若有效且归调用者持有，须结束对该页的其他访问。成功后不能继续用原指针。
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_map(
    handle: *mut c_void,
    va: u64,
    pa: u64,
    flags: u64,
) -> i32 {
    unsafe {
        apply(handle, |obj| {
            let flags = Permissions::from_flags(flags).ok_or(-22)?;
            let owner = obj.owner();
            // 先验证权限，再更改归属。空间内部要核对根页号，避免重复映射同一张物理页。
            pages::transfer(pa as usize, pages::Owner::Kernel, owner).map_err(|_| -22)?;
            if let Err(e) = obj.map_user_page(va as usize, pa as usize, flags) {
                // 即使目标页已有映射也要还原旧归属。还原失败说明页池记录已不一致。
                pages::transfer(pa as usize, owner, pages::Owner::Kernel)
                    .expect("无法把物理页还给调用者");
                return Err(error(e));
            }
            Ok(())
        })
    }
}

/// 撤销成功后把页交还给调用者，写出页首物理地址。
/// `handle` 指定来源空间，`va` 是用户虚拟页首。成功将物理页首写入 `out` 并返回 0。
/// 参数无效返回 -22，无对应用户映射返回 -2。失败时保留原输出。
///
/// # Safety
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。非空的输出指针必须对齐、可写，且不与空间对象重叠。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_unmap(handle: *mut c_void, va: u64, out: *mut u64) -> i32 {
    if out.is_null() {
        return -22;
    }
    unsafe {
        apply(handle, |obj| {
            let pa = obj.unmap_user_page(va as usize).map_err(error)?;
            // 撤下叶项并同步后再移交页，全部成功才把物理地址发布给调用者。
            pages::transfer(pa, obj.owner(), pages::Owner::Kernel).map_err(|_| -5)?;
            out.write(pa as u64);
            Ok(())
        })
    }
}

/// 查地址时保留页内偏移。将 PTE 中的 R、W、X 移回接口使用的低三位。
/// 在 `handle` 所指的空间翻译虚拟地址 `va`，成功把物理地址、权限和页大小写入 `out`，返回 0。
/// 缺项返回 -2，参数无效返回 -22，页表异常返回 -5。查到设备页时权限中不含 U。
///
/// # Safety
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。非空的输出指针必须对齐、可写，且不与空间对象重叠。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_lookup(
    handle: *mut c_void,
    va: u64,
    out: *mut Mapping,
) -> i32 {
    if out.is_null() {
        return -22;
    }
    unsafe {
        apply(handle, |obj| {
            // 问号先传播查表错误，再把没有映射的 None 换成 -2，确保错误路径不触碰 out。
            let t = obj.lookup_user(va as usize).map_err(error)?.ok_or(-2)?;
            out.write(Mapping {
                physical: t.physical as u64,
                permissions: (t.permissions.bits() >> 1) as u64 | if t.user { 8 } else { 0 },
                page_bytes: 4096,
            });
            Ok(())
        })
    }
}

/// 以页为单位建立一段初值为零的用户映射。
/// 在 `handle` 所指空间从虚拟页首 `va` 起分配 `count` 页，统一使用接口权限 `flags`。
/// 成功返回 0。页数为 0 也要检查句柄和权限。无效参数、冲突或内存不足返回负值，
/// 中途失败只撤销本次新增的映射。
///
/// # Safety
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_map_zeroed_range(
    handle: *mut c_void,
    va: u64,
    count: u64,
    flags: u64,
) -> i32 {
    unsafe {
        apply(handle, |obj| {
            let flags = Permissions::from_flags(flags).ok_or(-22)?;
            // 权限已换成硬件位号。由页表层统一检查整个范围、分配和回滚。
            obj.map_user_range_atomic(va as usize, count as usize, flags)
                .map_err(error)
        })
    }
}

/// 内部复制函数成功返回 ()。这里换成 C 调用者要的字节数。
/// `handle` 指定用户空间，`va` 是用户起点，`buffer` 是内核一端，`len` 是字节数。
/// `to_user` 为真时写向用户，反向时读取用户页。空复制只检查句柄，成功返回 `len`。
/// 空指针用法错误返回 -22，长度或地址溢出返回 -75，用户区间无法访问返回 -14。
///
/// # Safety
/// 建立切片时 `buffer` 涵盖的字节应已初始化，属于一块连续分配，且不与空间描述对象重叠。
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。非空的内核缓冲区覆盖指定范围，按方向可读或可写，不与用户页重叠。
unsafe fn copy(handle: *mut c_void, buffer: *mut u8, va: u64, len: u64, to_user: bool) -> i64 {
    let result = (|| {
        let obj = unsafe { object(handle) }?;
        if len == 0 {
            return Ok(0);
        }
        // 切片的总字节数不能超过 isize 的正上限。
        if len > isize::MAX as u64 {
            return Err(-75);
        }
        if buffer.is_null() {
            return Err(-22);
        }
        // 两个分支各自构造方向匹配的切片。写用户时内核源只需共享借用。
        if to_user {
            let bytes = unsafe { core::slice::from_raw_parts(buffer, len as usize) };
            user_copy::copy_out(obj, va as usize, bytes).map_err(copy_error)?;
        } else {
            let bytes = unsafe { core::slice::from_raw_parts_mut(buffer, len as usize) };
            user_copy::copy_in(obj, va as usize, bytes).map_err(copy_error)?;
        }
        Ok(len as i64)
    })();
    // 把闭包里问号传回的负 i32 错误码扩成 i64，保持原来的符号。
    result.unwrap_or_else(i64::from)
}

/// 从用户页读出字节，写入内核缓冲区。
/// `handle` 提供源空间，从用户地址 `va` 读取 `len` 字节到 `out`。全段都满足 U、R 才复制。
/// 成功返回字节数，空复制不访问数据。参数、溢出或用户访问错误返回负值，不改目的区。
///
/// # Safety
/// 构造可变字节切片时，缓冲区须位于同一块分配内，字节已初始化，且不与空间描述对象重叠。
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。非空的 out 提供独占、可写的 len 字节，不与用户页重叠。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_copy_in(
    handle: *mut c_void,
    out: *mut u8,
    va: u64,
    len: u64,
) -> i64 {
    // false 选择从用户页读入内核缓冲区，用户一侧需要读权限。
    unsafe { copy(handle, out, va, len, false) }
}

/// 把内核缓冲区的内容写进用户页。
/// `handle` 提供目标空间。从 `source` 向用户地址 `va` 写入 `len` 字节，整段都须满足 U、W。
/// 成功返回字节数，空复制不访问数据。参数、溢出或用户访问错误返回负值，不改目的区。
///
/// # Safety
/// 源字节须已初始化，位于同一块分配内，且不与空间描述对象重叠。
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。非空的 source 提供可读的 len 字节，不与用户页重叠。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_copy_out(
    handle: *mut c_void,
    va: u64,
    source: *const u8,
    len: u64,
) -> i64 {
    // true 选择向用户空间写。去掉裸指针的 const 是为了复用签名，实际只读内核源。
    unsafe { copy(handle, source.cast_mut(), va, len, true) }
}

/// 传空指针时切回启动页表，传有效句柄时使用对应的根。
/// `handle` 决定目标根，操作完成返回 0。换根后同步本 hart 的翻译，仍在 S 态执行。
///
/// # Safety
/// 新根须继续映射正在使用的内核代码、栈和数据。
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。切换后要保留新根。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_activate(handle: *mut c_void) -> i32 {
    // 启动根没有 Space 句柄，直接由链接符号取得其物理地址。
    if handle.is_null() {
        unsafe { activate_boot() };
    } else {
        match unsafe { object(handle) } {
            Ok(space) => unsafe { space.activate() },
            Err(e) => return e,
        }
    }
    0
}

/// 只传根页地址。进入 U 态以前已经结束对 Space 的借用。
/// 借 `handle` 的根，从两字节对齐的用户地址 `entry` 执行，初始栈指针 `sp` 须按 16 字节对齐。
/// 用户退出或故障后把状态和原因写入 `out` 并返回 0。参数错误返回 -22，嵌套执行返回 -16，
/// 两种情况下都未进入用户态，输出保持原样。
///
/// # Safety
/// 执行期间根和内核映射必须保持有效，用户程序不能访问结果缓冲区。
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。非空的输出指针必须对齐、可写，且不与空间对象重叠。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_execute(
    handle: *mut c_void,
    entry: u64,
    sp: u64,
    out: *mut crate::user_entry::UserResult,
) -> i32 {
    // 复制物理地址后结束可变借用，不能把 Rust 引用带过切栈、换根和执行用户代码的过程。
    let root = match unsafe { object(handle) } {
        Ok(obj) => obj.root,
        Err(e) => return e,
    };
    unsafe { crate::user_entry::execute_root(root, entry as usize, sp as usize, out) }
}

/// 先检查能否销毁。仍在使用的空间要保留句柄，不能提前取回 Box。
/// 成功销毁 `handle` 对应的私有页和描述对象后返回 0。空句柄返回 -22，
/// 空间归任务所有返回 -1，当前根仍在使用返回 -16。这些检查失败时不改变句柄。
///
/// # Safety
/// 非空句柄指向仍在使用的 Space，调用期间由本函数独占。成功返回后不能再使用旧句柄。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_destroy(handle: *mut c_void) -> i32 {
    let rc = unsafe {
        apply(handle, |obj| {
            // 从任务借来的句柄没有销毁权，等 join 回收。
            if obj.task_owned {
                return Err(-1);
            }
            obj.release_pages().map_err(error)
        })
    };
    if rc != 0 {
        return rc;
    }
    // 私有页和根都已归还。最后释放保存 Space 对象的那块内核堆内存。
    unsafe { drop(Box::from_raw(handle.cast::<Space>())) };
    0
}
