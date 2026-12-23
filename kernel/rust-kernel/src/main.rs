#![no_std]
//! 启动汇编把处理器交给我们的第一段 Rust 代码。

// 在其他模块里可以用 crate::sbi 等名字调用这些库。
pub use oslab_abi as abi;
pub use oslab_console as console;
pub use oslab_kernel_heap as heap;
pub use oslab_runtime as runtime;
pub use oslab_sbi as sbi;

#[path = "../config/platform.rs"]
pub mod platform;
#[path = "../lib/lab_api.rs"]
pub mod lab_api;

// 目前还没有串口驱动。实验一之后，可以在等待前打印 _info 帮助排错。
#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    runtime::oslab_kernel_panic()
}

// 实验一

const UART: usize = platform::UART0_BASE as usize;

unsafe fn uart_read(offset: usize) -> u8 {
    unsafe { core::ptr::read_volatile((UART + offset) as *const u8) }
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_uart_put(byte: u8) {
    unsafe {
        while uart_read(5) & 0x20 == 0 { }
        core::ptr::write_volatile(UART as *mut u8, byte);
    }
}

/// 尝试接收一个字节。暂无输入时立即返回 -1。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_uart_try_get() -> i32 {
    unsafe {
        if uart_read(5) & 0x01 == 0 {
            return -1;
        }
        i32::from(core::ptr::read_volatile(UART as *const u8))
    }
}

/// 等最后一个字节的每一位都发送完毕再返回。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_uart_flush() {
    unsafe {
        while uart_read(5) & 0x40 == 0 { }
    }
}

/// 用行读取器收一整行并回显
fn read_one_line() {
    let mut buf = [0u8; 64];
    let Ok(mut reader) = console::LineReader::new(&mut buf) else {
        return;
    };
    let _ = console::write_line(format_args!("请输入一行，按回车确认："));
    console::flush();

    loop {
        match reader.poll() {
            console::LineResult::Pending => continue,
            console::LineResult::Ready => {
                let line = reader.line();
                let _ = console::write_fmt(format_args!("收到 {} 字节：", line.len()));
                for &byte in line {
                    console::put(byte);
                }
                console::put(b'\n');
            }
            other => {
                let _ = console::write_line(format_args!("读行失败，结果是 {:?}", other));
            }
        }
        console::flush();
        return;
    }
}

// 实验二

use core::sync::atomic::{AtomicUsize, Ordering::Relaxed};

unsafe extern "C" {
    fn oslab_linking_external_add(x: u64) -> u64;
    fn oslab_linking_external_callback(
        x: u64,
        f: extern "C" fn(u64) -> u64,
    ) -> u64;
}

static CALLS: AtomicUsize = AtomicUsize::new(0);

extern "C" fn triple(x: u64) -> u64 {
    CALLS.fetch_add(1, Relaxed);
    x * 3
}

fn try_input(x: u64) {
    CALLS.store(0, Relaxed);
    let direct = unsafe { oslab_linking_external_add(x) };
    let back = unsafe { oslab_linking_external_callback(x, triple) };
    let n = CALLS.load(Relaxed);
    let _ = console::oslab_println!(
        "x={} direct={} callback={} calls={}",
        x,
        direct,
        back,
        n
    );
}

fn try_heap() {
    use core::alloc::Layout;

    let layout = Layout::from_size_align(32, 16).unwrap();
    let Ok(p) = heap::fallible_allocate(layout) else {
        let _ = console::oslab_println!("alloc failed");
        return;
    };

    let low = p.as_ptr() as usize & 15;

    let last = unsafe {
        let end = p.as_ptr().add(31);
        end.write(90);
        let byte = end.read();

        heap::deallocate(p, layout);
        byte
    };

    let _ = console::oslab_println!("low={} last={}", low, last);
}

unsafe extern "C" {
    static mut __ramdisk_start: u8;
    static __ramdisk_used_end: u8;
}

fn read_version() {
    let start = &raw const __ramdisk_start as usize;
    let end = &raw const __ramdisk_used_end as usize;

    if end >= start && end - start > 8 {
        let byte = unsafe { ((start + 8) as *const u8).read() };
        let _ = console::oslab_println!("version byte={}", byte);
    }
}

fn try_course_input() {
    use core::alloc::Layout;
    use core::ffi::CStr;

    let count = unsafe { lab_api::oslab_course_input_count() };
    if count == 0 {
        let _ = console::oslab_println!("no course input");
        return;
    }

    let mut chosen: Option<(usize, *const core::ffi::c_char, usize)> = None;
    for i in 0..count {
        let size = unsafe { lab_api::oslab_course_input_size(i) };
        if size > 0 {
            let name = unsafe { lab_api::oslab_course_input_name(i) };
            if !name.is_null() {
                chosen = Some((i, name, size));
                break;
            }
        }
    }

    let Some((_index, name, n)) = chosen else {
        let _ = console::oslab_println!("no valid course input");
        return;
    };

    let name_str = unsafe { CStr::from_ptr(name) }.to_str().unwrap_or("?");
    let Ok(layout) = Layout::from_size_align(n, 16) else {
        let _ = console::oslab_println!("bad layout");
        return;
    };

    let Ok(p) = heap::fallible_allocate(layout) else {
        let _ = console::oslab_println!("alloc failed");
        return;
    };

    unsafe {
        core::slice::from_raw_parts_mut(p.as_ptr(), n).fill(0x5a);
    }

    let short = unsafe {
        lab_api::oslab_course_input_copy(name, p.as_ptr().cast(), n - 1)
    };

    let unchanged = unsafe {
        (0..n).all(|i| *p.as_ptr().add(i) == 0x5a)
    };

    let full = unsafe {
        lab_api::oslab_course_input_copy(name, p.as_ptr().cast(), n)
    };

    let _ = console::oslab_println!("file={} size={}", name_str, n);
    let _ = console::oslab_println!(
        "cap={} ret={} unchanged={}",
        n - 1,
        short,
        u8::from(unchanged)
    );
    let _ = console::oslab_println!("cap={} ret={}", n, full);

    unsafe {
        heap::deallocate(p, layout);
    }
}

// 实验三

#[repr(C, align(16))]
struct Frame {
    x: [usize; 32],
    sstatus: usize,
    sepc: usize,
    scause: usize,
    stval: usize,
    kernel_sp: usize,
}

const _: () = assert!(core::mem::size_of::<Frame>() == 304);
core::arch::global_asm!(include_str!("trap.S"));
unsafe extern "C" {
    fn trap_entry();
}

static TICKS: AtomicUsize = AtomicUsize::new(0);

fn read_time() -> u64 {
    let now: u64;
    unsafe {
        core::arch::asm!("rdtime {}", out(reg) now);
    }
    now
}

fn trap_stop(f: &Frame) -> ! {
    let _ = console::oslab_println!(
        "trap stop: scause={:#x} sepc={:#x} sstatus={:#x} stval={:#x}",
        f.scause,
        f.sepc,
        f.sstatus,
        f.stval
    );
    console::flush();
    let _ = sbi::oslab_sbi_system_reset(0, 0);
    runtime::oslab_unimplemented()
}

#[unsafe(no_mangle)]
extern "C" fn dispatch(f: &mut Frame) {
    // 第一次只接受来自 S 态的时钟中断。
    if f.sstatus & (1 << 8) == 0 || f.scause != 0x8000_0000_0000_0005 {
        trap_stop(f);
    }

    let ticks = TICKS.fetch_add(1, Relaxed) + 1;
    let deadline = if ticks < 3 {
        read_time().wrapping_add(10_000)
    } else {
        u64::MAX
    };

    let ret = sbi::oslab_sbi_time_set_timer(deadline);
    if ret.error != 0 {
        trap_stop(f);
    }
    // 保留 f 中的 sepc 和所有整数寄存器，返回到被打断的循环。
}

fn run_s_timer_exercise() {
    let (status, enables): (usize, usize);
    unsafe {
        // 先保存原状态并关闭 SIE，再安装入口。
        core::arch::asm!(
            "csrrci {}, sstatus, 2",
            "csrr {}, sie",
            out(reg) status,
            out(reg) enables
        );
        core::arch::asm!(
            "csrw stvec, {}",
            in(reg) trap_entry as *const () as usize
        );
    }

    let _ = console::oslab_println!("before: ticks={}", TICKS.load(Relaxed));

    let start = read_time();
    let set = sbi::oslab_sbi_time_set_timer(start.wrapping_add(10_000));
    if set.error == 0 {
        unsafe {
            // 先开 sie.STIE，最后才开 sstatus.SIE。
            core::arch::asm!(
                "csrw sie, {}",
                "csrsi sstatus, 2",
                in(reg) 32usize
            );
        }

        while TICKS.load(Relaxed) < 3 && read_time().wrapping_sub(start) < 10_000_000 {
            core::hint::spin_loop();
        }
    } else {
        let _ = console::oslab_println!("set.error={}", set.error);
    }

    // 离开循环后先关中断，再撤销期限。
    unsafe {
        core::arch::asm!("csrci sstatus, 2");
    }
    let cancel = sbi::oslab_sbi_time_set_timer(u64::MAX);
    if cancel.error == 0 {
        unsafe {
            core::arch::asm!("csrw sie, {}", in(reg) enables);
            if status & 2 != 0 {
                core::arch::asm!("csrsi sstatus, 2");
            }
        }
        let _ = console::oslab_println!("after: ticks={}", TICKS.load(Relaxed));
    } else {
        let _ = console::oslab_println!("cancel.error={}", cancel.error);
    }
}

/// 汇编启动时已启用 Sv39，准备好内核栈和内核堆。
/// 函数签名中的 `!` 表示它不会返回给启动代码。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 实验二 Testcase

    // try_input(7);
    // try_input(9);

    // let v = sbi::oslab_sbi_base_get_spec_version();
    // let t = sbi::oslab_sbi_base_probe_extension(sbi::SBI_EID_TIME);
    // let s = sbi::oslab_sbi_base_probe_extension(sbi::SBI_EID_SRST);

    // if v.error == 0 {
    //     let _ = console::oslab_println!("SBI={:#x}", v.value);
    // }

    // if t.error == 0 && s.error == 0 {
    //     let _ = console::oslab_println!(
    //         "TIME={} SRST={}",
    //         u8::from(t.value != 0),
    //         u8::from(s.value != 0)
    //     );
    // }

    // let now = read_time();

    // if t.error == 0 && t.value != 0 && now < u64::MAX - 50_000 {
    //     let set = sbi::oslab_sbi_time_set_timer(now + 50_000);
    //     let off = sbi::oslab_sbi_time_set_timer(u64::MAX);

    //     let _ = console::oslab_println!("set={} cancel={}", set.error, off.error);
    // }

    // try_heap();
    // try_heap();

    // let _ = console::oslab_println!(
    //     "RAM=[{:#x},{:#x}) UART={:#x} Hz={}",
    //     platform::RAM_BASE,
    //     platform::RAM_END,
    //     platform::UART0_BASE,
    //     platform::TIMEBASE_FREQUENCY_HZ
    // );

    // read_version();
    // try_course_input();

    // unsafe { lab_api::oslab_judge_lab_2_testcase() };
    
    run_s_timer_exercise();

    console::flush();
    let stop = sbi::oslab_sbi_system_reset(0, 0);
    let _ = console::write_line(format_args!("shutdown error={}", stop.error));
    runtime::oslab_unimplemented()
}
