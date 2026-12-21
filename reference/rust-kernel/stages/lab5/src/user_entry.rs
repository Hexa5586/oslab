//! 在指定的根页表上运行一段用户代码，退出或出错时回到原来的函数调用处。

use crate::{
    sv39::{USER_END, USER_START},
    trap::TrapFrame,
};
use core::{
    arch::global_asm,
    sync::atomic::{AtomicBool, Ordering},
};

/// 16 KiB 的独立内核陷阱栈。内部字节数组按 16 字节对齐，栈从末端向低地址增长。
#[repr(C, align(16))]
struct Stack([u8; 16384]);

/// 内核调用者的返回现场。汇编把寄存器 x0 到 x31 写到前 256 字节，随后是 `sstatus` 和 `satp`。
#[repr(C)]
struct ReturnState {
    /// 通用寄存器按编号存放。恢复 x1 和 x2 就能找回调用者的返回地址和原栈。
    x: [usize; 32],
    /// 进入用户态时关中断前的状态。返回时据此恢复原有的中断开关。
    sstatus: usize,
    /// 调用者先前的地址翻译配置，结束用户执行时恢复。
    satp: usize,
}

/// 编译期核对 `raw_user.S` 的保存区。即使总大小没变，字段错位也会在这里报错。
const _: () = {
    assert!(size_of::<ReturnState>() == 272);
    assert!(core::mem::offset_of!(ReturnState, sstatus) == 256);
    assert!(core::mem::offset_of!(ReturnState, satp) == 264);
};

pub(crate) use crate::lab_api::OslabUserResult as UserResult;

/// 用户陷入时汇编在这里建立陷阱帧。处理帧时只能单独借用 `SAVED`，不能借用整张栈。
static mut TRAP_STACK: Stack = Stack([0; 16384]);
/// 同步调用借出的唯一一份返回现场。汇编进入 U 态前写入，`finish` 只在调用仍有效时读取。
static mut SAVED: ReturnState = ReturnState {
    x: [0; 32],
    sstatus: 0,
    satp: 0,
};
/// 保存区和陷阱栈的占用标记。进入用户态前置位，恢复调用者并写好结果才清除。
static ACTIVE: AtomicBool = AtomicBool::new(false);

global_asm!(include_str!("raw_user.S"));

unsafe extern "C" {
    /// 保存调用者现场到 `context`，换用 `satp` 指定的页表并从用户地址 `entry` 执行。
    /// `sp` 是用户栈指针，`kernel_sp` 留给陷入时换栈。`argv` 传给 a1，短程序用 0。
    /// 汇编恢复原栈后返回 `finish` 留在 a0 的非负退出状态或负错误码。
    ///
    /// # Safety
    /// `context` 必须是独占、对齐且可写的保存区。新旧页表都要映射内核及其栈。
    /// 陷阱入口必须就绪，`kernel_sp` 指向独立、对齐的内核栈顶，直到本次调用结束。
    fn oslab_raw_user_run(
        satp: usize,
        entry: usize,
        sp: usize,
        kernel_sp: usize,
        context: *mut ReturnState,
        argv: usize,
    ) -> i64;

    /// 最后一次 `sret` 的内核目标。这里的 `ret` 按恢复的 ra 回到原调用点。
    ///
    /// # Safety
    /// 只能把此符号用作已恢复内核页表、sp 和 ra 后的返回地址，a0 应包含本次执行的结果。
    fn oslab_raw_user_resume();
}

/// 在页对齐的根表 `root` 上同步执行用户代码。`entry` 必须是用户区内的偶地址，
/// `sp` 按 16 字节对齐，可等于用户区上界。完成后返回 0，并向 `out` 写入状态和原因。
/// 原因 1 表示正常退出，2 表示出错。参数无效或保存区正忙返回负错误码，不改 `out`。
///
/// # Safety
/// 在本课单核上调用。`root` 是仍然有效的物理根表，保留内核代码、栈和静态区的映射。
/// 非空 `out` 指向一个对齐、可写的内核对象，调用期间不能再从别处借用它。
pub(crate) unsafe fn execute_root(
    root: usize,
    entry: usize,
    sp: usize,
    out: *mut UserResult,
) -> i32 {
    // 先核对地址范围和对齐。入口能否取指由实际执行检验，取指异常也有结束结果。
    if out.is_null()
        || root % 4096 != 0
        || !(0x80200000..0x9000_0000).contains(&root)
        || !(USER_START..USER_END).contains(&entry)
        || entry % 2 != 0
        || !(USER_START..=USER_END).contains(&sp)
        || sp % 16 != 0
    {
        return -crate::abi::EINVAL as i32;
    }

    // 只有一份内核保存区。调用尚未返回时不能再进入一次。
    if ACTIVE.swap(true, Ordering::Acquire) {
        return -crate::abi::EBUSY as i32;
    }
    // 无参 ELF 的栈顶放 argc，下一格是 argv[0]。短指令练习不接收这个指针。
    let argv = if crate::task::current_id().is_some() {
        sp + 8
    } else {
        0
    };

    // 只把地址传给汇编。陷入期间，Rust 还要在这块栈上读写 TrapFrame。
    let top = (&raw mut TRAP_STACK) as usize + size_of::<Stack>();
    let saved = &raw mut SAVED;
    // 模式号 8 放在最高四位。根表地址按 4 KiB 对齐，右移 12 位得到物理页号。
    let satp = (8usize << 60) | (root >> 12);
    let status = unsafe { oslab_raw_user_run(satp, entry, sp, top, saved, argv) };
    unsafe {
        // 回到内核后，把程序本身的结果与本函数是否完成执行分开报告。
        out.write(UserResult {
            status,
            reason: if status >= 0 { 1 } else { 2 },
        })
    };
    // 已经换回原来的栈，汇编也已返回，这次才算用完保存区。
    ACTIVE.store(false, Ordering::Release);
    0
}

/// 把用户陷阱帧 `frame` 改写为内核返回现场。用 `result` 替换原来的 a0，
/// 使最后的 `sret` 和 `ret` 能把结果交给 `execute_root`。
fn finish(frame: &mut TrapFrame, result: i64) {
    // 从用户态回来，汇编早已填好 SAVED。这里只读，frame 则在另一块内存里。
    let saved = unsafe { &*(&raw const SAVED) };
    unsafe { crate::sv39::activate_satp(saved.satp) };
    frame.x = saved.x;
    frame.x[10] = result as usize;
    // SPP 置 1，返回 S 态。把原 SIE 移到 SPIE，留给 sret 恢复。
    frame.sstatus = (saved.sstatus & !0x122) | 0x100 | ((saved.sstatus & 2) << 4);
    // 汇编从此帧恢复时将回到内核，sscratch 应重新为零。
    frame.sepc = oslab_raw_user_resume as *const () as usize;
    frame.kernel_sp = 0;
}

/// 判断 `frame` 是否来自这次同步执行。处理后返回真，帧中指定继续用户代码或返回内核调用者。
/// 其他来源和无法识别的中断返回假，由通用分派函数处理。
pub fn handle(frame: &mut TrapFrame) -> bool {
    if !ACTIVE.load(Ordering::Relaxed) || frame.sstatus & 0x100 != 0 {
        return false;
    }
    // 原因 8 是 U 态 ecall，a7 给出调用号，a0 给出 exit 状态。
    match frame.scause {
        8 if frame.x[17] == crate::abi::SYS_EXIT => {
            let code = frame.x[10];
            // ELF 任务只保留低八位。直接执行的短程序还要能传回 4660 这样的状态。
            let code = if crate::task::current_id().is_some() {
                code & 0xff
            } else {
                code
            };
            // 超出非负有符号 32 位整数范围的状态会使本次执行以 -EINVAL 结束。
            let result = i32::try_from(code)
                .map(i64::from)
                .unwrap_or(-crate::abi::EINVAL);
            finish(frame, result);
        }
        8 => {
            // 只有 ELF 任务才有自己的可查询地址空间，能按用户地址实现 write。
            let result = match (crate::task::current_id(), frame.x[17]) {
                (Some(_), crate::abi::SYS_WRITE) => {
                    crate::task::write(frame.x[10], frame.x[11], frame.x[12])
                }
                _ => Err(crate::abi::ENOSYS),
            };
            frame.x[10] = result.unwrap_or_else(|e| (-e as isize) as usize);
            // ecall 占四字节。即使调用号未知，也要跳过它。
            frame.sepc += 4;
        }
        c if c == ((1usize << 63) | 5) => {
            // 时钟可以打断任意指令。原 sepc 要留给 sret。
            crate::time::set_absolute(u64::MAX).expect("取消用户程序的时钟失败");
        }
        c if c & (1usize << 63) == 0 => {
            // 同步异常若原地返回可能立即再次触发。保留原始现场供诊断，再结束执行。
            crate::diagnostic::report(frame);
            finish(frame, -crate::abi::EFAULT);
        }
        _ => return false,
    }
    true
}
