//! OpenSBI 在 RV64 上的寄存器约定。
use crate::RawResult;

#[cfg(not(target_arch = "riscv64"))]
compile_error!("the production SBI backend requires an RV64 target");

/// 在 S 态执行一次 SBI 调用。`arg0`、`arg1`、`arg2`、`arg3`、`arg4`、`arg5`
/// 分别放入 a0 到 a5，未使用的位置传零。a6 用 `fid` 选功能，a7 用 `eid` 选扩展。
/// 固件若返回，原样带回 a0 中的有符号状态和 a1 中的机器字。先判断状态再解释结果。
///
/// # Safety
/// 参数须符合该扩展的约定。如果传递地址，调用方要保证整段内存在固件使用期间可访问。
#[cfg(target_arch = "riscv64")]
#[inline(never)]
#[allow(clippy::too_many_arguments)]
pub(crate) unsafe fn call(
    arg0: usize,
    arg1: usize,
    arg2: usize,
    arg3: usize,
    arg4: usize,
    arg5: usize,
    fid: usize,
    eid: usize,
) -> RawResult {
    // 输入时放头两个参数，返回时固件复用 a0、a1 传回状态和结果。
    let mut a0 = arg0;
    let mut a1 = arg1;
    // 这段汇编不改栈。固件可能访问内存，所以不能标成 nomem。
    unsafe {
        core::arch::asm!(
            "ecall",
            inlateout("a0") a0,
            inlateout("a1") a1,
            in("a2") arg2,
            in("a3") arg3,
            in("a4") arg4,
            in("a5") arg5,
            in("a6") fid,
            in("a7") eid,
            options(nostack),
        );
    }
    // 按有符号机器字解释 a0，以保留负错误码。a1 仍是原始位值。
    RawResult {
        error: a0 as isize,
        value: a1,
    }
}

/// 为关机前的内存和设备访问建立顺序。串口是否已经发完还要看 TEMT。
#[cfg(target_arch = "riscv64")]
#[inline(never)]
pub(crate) fn fence_iorw() {
    // fence 只约束访存顺序，不改栈。
    unsafe {
        core::arch::asm!("fence iorw, iorw", options(nostack));
    }
}
