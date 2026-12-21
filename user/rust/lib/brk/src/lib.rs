// SPDX-License-Identifier: MIT
#![no_std]

use core::sync::atomic::{AtomicI32, Ordering};

mod contract;

const _: () = assert!(core::mem::size_of::<usize>() == 8);

// 每份用户映像各有一份错误号。
static ERRNO: AtomicI32 = AtomicI32::new(0);

/// 读取上次 `sbrk` 失败时记下的正错误号。后来的成功调用不会清除它。
pub fn oslab_rust_errno() -> i32 {
    ERRNO.load(Ordering::Relaxed)
}

#[cfg(target_arch = "riscv64")]
#[inline(always)]
unsafe fn invoke_brk(requested: usize) -> usize {
    let mut result = requested;
    unsafe {
        core::arch::asm!(
            "ecall",
            inlateout("a0") result,
            in("a1") 0_usize, in("a2") 0_usize, in("a3") 0_usize,
            in("a4") 0_usize, in("a5") 0_usize, in("a6") 0_usize,
            in("a7") contract::SYS_BRK,
            options(nostack),
        );
    }
    result
}

#[cfg(not(target_arch = "riscv64"))]
compile_error!("oslab-brk requires RV64");

/// 按地址调整当前任务的堆尾，新堆尾本身不属于堆内可访问区。
///
/// - `requested`  传 0 查询。目标地址可从初始堆尾取到 `0x3ffffdf000`，含两端，以字节为单位，增长不能覆盖已有的其他映射。
///
/// 成功返回实际堆尾，拒绝请求时返回原堆尾。判断成功与否要把实际地址和目标地址比较。
///
/// # Safety
/// 在课程用户态调用。与其他用堆代码协调，收缩前先结束所有对将被收回区域的访问。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_brk(requested: usize) -> usize {
    unsafe { invoke_brk(requested) }
}

fn fail() -> *mut u8 {
    ERRNO.store(contract::ENOMEM, Ordering::Relaxed);
    usize::MAX as *mut u8
}

/// 按有符号字节增量移动堆尾。先查询旧地址，再检查新地址能否到达。
///
/// - `increment`  正数增长，负数收缩，0 只查询。旧堆尾加增量不能溢出，结果从堆起点到 `0x3ffffdf000`，含两端。
///
/// 成功返回原堆尾，保留原错误号。失败返回所有位都是 1 的指针，[`oslab_rust_errno`] 读到 `ENOMEM`（12）。
///
/// # Safety
/// 调用期间独占堆的调整权，缩堆前不再持有依赖待收回字节的引用或指针。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sbrk(increment: i64) -> *mut u8 {
    let old = unsafe { oslab_rust_sys_brk(0) };
    let Some(old_signed) = i64::try_from(old).ok() else {
        return fail();
    };
    if increment == 0 {
        return old as *mut u8;
    }
    let Some(target_signed) = old_signed.checked_add(increment) else {
        return fail();
    };
    let Ok(target) = usize::try_from(target_signed) else {
        return fail();
    };
    if unsafe { oslab_rust_sys_brk(target) } != target {
        return fail();
    }
    old as *mut u8
}
