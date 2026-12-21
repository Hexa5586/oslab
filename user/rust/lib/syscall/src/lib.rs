// SPDX-License-Identifier: MIT
#![no_std]

#[allow(dead_code)]
mod contract;

/// 总长 16 字节。纳秒部分的取值从 0 到 999999999。
#[repr(C)]
pub struct SysTimespec {
    pub tv_sec: i64,
    pub tv_nsec: i64,
}

const _: () = assert!(core::mem::size_of::<SysTimespec>() == 16);
const _: () = assert!(core::mem::align_of::<SysTimespec>() == 8);

#[cfg(target_arch = "riscv64")]
#[inline(always)]
unsafe fn invoke(number: u64, args: [u64; 6]) -> i64 {
    let mut result = args[0];
    unsafe {
        core::arch::asm!(
            "ecall",
            inlateout("a0") result,
            in("a1") args[1],
            in("a2") args[2],
            in("a3") args[3],
            in("a4") args[4],
            in("a5") args[5],
            in("a6") 0_u64,
            in("a7") number,
            options(nostack),
        );
    }
    result as i64
}

#[cfg(not(target_arch = "riscv64"))]
compile_error!("oslab-syscall requires RV64");

/// 读取已经到达的串口字节。没有数据时让出处理器，有数据就能返回。
///
/// - `fd`  只接受 0（标准输入），且调用者须拥有标准输入，否则返回 `-9`。
/// - `buffer`（写出）  用户缓冲区，必须能写入请求的全部字节。只覆盖实际读到的部分，不补末尾的零。
/// - `count`  最多读取的字节数，范围从 0 到缓冲区的可写长度。输入归属和描述符有效时，传 0 立即返回 0。
///
/// 成功返回实际字节数，可能小于 `count`。零字节也是数据。失败返回负错误码，等待时失去输入返回 `-9`。
///
/// # Safety
/// 在课程用户态调用。正长度时独占可写区直至调用返回，即使任务暂时等待也不能复用缓冲区。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_read(fd: i32, buffer: *mut u8, count: u64) -> i64 {
    unsafe {
        invoke(
            contract::SYS_READ,
            [(fd as i64) as u64, buffer as u64, count, 0, 0, 0],
        )
    }
}

/// 向串口发送一段用户数据。开始发送前检查整个源区。
///
/// - `fd`  1 代表标准输出，2 代表标准错误，其他值返回 `-9`。
/// - `buffer`  用户缓冲区。按长度发送，遇到零字节也照常输出。
/// - `count`  要写的字节数，范围从 0 到缓冲区的可读长度，没有一页的限制。描述符有效时传 0 立即返回 0。
///
/// 返回实际写出的字节数。只写出一部分时从第一个没写出的字节继续，失败返回负错误码。
///
/// # Safety
/// 在课程用户态调用。正长度时确保源区可读，调用期间内容保持不变。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_write(fd: i32, buffer: *const u8, count: u64) -> i64 {
    unsafe {
        invoke(
            contract::SYS_WRITE,
            [(fd as i64) as u64, buffer as u64, count, 0, 0, 0],
        )
    }
}

/// 结束当前用户程序，机器继续运行。调用不返回。
///
/// - `status`  正常任务退出时可传任意 32 位有符号数，回收任务和完成通知只交付低 8 位，即 0 到 255。
///
/// 在 `oslab_space_execute` 的同步练习中，合法值是 0 到有符号 32 位整数的最大值，结果保留完整的值。负数算用户故障。
///
/// # Safety
/// 在课程用户态调用。不会展开栈或运行尚未执行的析构函数，请先完成必要的清理。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_exit(status: i32) -> ! {
    let _ = unsafe { invoke(contract::SYS_EXIT, [(status as i64) as u64, 0, 0, 0, 0, 0]) };
    loop {
        core::hint::spin_loop();
    }
}

/// 按相对时长睡眠。普通时钟抢占不会中止这次睡眠。
///
/// - `request`  可读的 16 字节时长。秒数非负，纳秒部分为 0 到 999999999。两项都为 0 时立即成功。
/// - `remainder`（写出）  可传空指针。非空时提供可写的 16 字节对象。仅在支持且实际发生睡眠中断时接收剩余时长。
///
/// 到期返回 0。时长非法返回 `-22`，计算期限溢出返回 `-75`，若中断睡眠则返回 `-4`。
///
/// # Safety
/// 在课程用户态调用。保证请求对象可读，非空的剩余时长输出在返回前一直可写。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_sleep(
    request: *const SysTimespec,
    remainder: *mut SysTimespec,
) -> i64 {
    unsafe {
        invoke(
            contract::SYS_SLEEP,
            [request as u64, remainder as u64, 0, 0, 0, 0],
        )
    }
}

/// 主动让出处理器，保持就绪，不等待特定事件。
///
/// 再次运行本任务时返回 0。
///
/// # Safety
/// 在课程用户态执行。调用期间其他就绪任务可能获得处理器。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_yield() -> i64 {
    unsafe { invoke(contract::SYS_YIELD, [0; 6]) }
}
