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

extern crate alloc;
mod argv_stack;
mod elf_validate;
mod elf_loader;
mod task;
mod kernel_api;
mod time;
mod sleep;
mod stdio;
mod teaching;
mod mq;
mod minifs;
mod minifs_user;
mod spawn;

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

use core::sync::atomic::{
    AtomicBool,
    AtomicUsize,
    Ordering::{Acquire, Relaxed, Release},
};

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

// 从课程内存盘的两端算出实际镜像长度，再挂载这份镜像。
fn mount_course() -> i32 {
    let start = &raw mut __ramdisk_start;
    let end = &raw const __ramdisk_used_end as usize;
    let Some(length) = end.checked_sub(start as usize) else {
        return -22;
    };
    unsafe {
        lab_api::oslab_minifs_mount(start.cast(), length as u64)
    }
}

// 在已挂载的镜像中查找 cat，打印长度和文件开头 4 个字节。
fn show_cat() {
    let mut pointer: *const u8 = core::ptr::null();
    let mut length = 0u64;
    let rc = unsafe {
        lab_api::oslab_minifs_lookup(
            b"cat".as_ptr(),
            3,
            &mut pointer,
            &mut length,
        )
    };
    let _ = console::oslab_println!(
        "cat lookup={} bytes={}",
        rc,
        length
    );
    if rc == 0 && !pointer.is_null() && length >= 4 {
        let bytes = unsafe {
            core::slice::from_raw_parts(pointer, 4)
        };
        let _ = console::oslab_println!(
            "{:x} {:x} {:x} {:x}",
            bytes[0],
            bytes[1],
            bytes[2],
            bytes[3]
        );
    }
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
    fn enter_user(
        satp: usize,
        entry: usize,
        sp: usize,
        kernel_sp: usize,
        context: *mut Saved,
        argv: usize,
    ) -> i64;
    fn resume();
}

static TICKS: AtomicUsize = AtomicUsize::new(0);

/// 内核调用者的保存区：32 个寄存器、进入前的 sstatus 和 satp。
#[repr(C)]
struct Saved {
    x: [usize; 32],
    sstatus: usize,
    satp: usize,
}

const _: () = {
    assert!(core::mem::size_of::<Saved>() == 272);
    assert!(core::mem::offset_of!(Saved, sstatus) == 256);
    assert!(core::mem::offset_of!(Saved, satp) == 264);
};

/// 用户态陷入时使用的 16 KiB 独立内核陷阱栈。
#[repr(C, align(16))]
struct TrapStack([u8; 16384]);

static mut TRAP_STACK: TrapStack = TrapStack([0; 16384]);
static mut SAVED: Saved = Saved {
    x: [0; 32],
    sstatus: 0,
    satp: 0,
};
pub(crate) static ACTIVE: AtomicBool = AtomicBool::new(false);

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

/// 把用户陷阱帧改写成返回内核调用者的现场。
fn finish(f: &mut Frame, result: i64) {
    let saved = unsafe { &*(&raw const SAVED) };

    // 切回调用 execute 前的页表根，根不同才刷新翻译。
    let current_satp: usize;
    unsafe {
        core::arch::asm!("csrr {}, satp", out(reg) current_satp);
        if current_satp != saved.satp {
            core::arch::asm!("csrw satp, {}", "sfence.vma", in(reg) saved.satp);
        }
    }

    f.x = saved.x;
    f.x[10] = result as usize; // a0 带回退出值或负错误码。

    // 清 SIE、SPIE、SPP 后置 SPP，保留原 SIE 到 SPIE。
    f.sstatus = (saved.sstatus & !(0x2 | 0x20 | 0x100))
        | 0x100
        | ((saved.sstatus & 0x2) << 4);
    f.sepc = resume as *const () as usize;
    f.kernel_sp = 0;
}

#[unsafe(no_mangle)]
extern "C" fn dispatch(f: &mut Frame) {
    const SCAUSE_TIMER: usize = (1usize << 63) | 5;

    // 来自 S 态：只接受时钟中断，交给睡眠/抢占模块处理。
    if f.sstatus & (1 << 8) != 0 {
        if f.scause != SCAUSE_TIMER {
            trap_stop(f);
        }
        crate::sleep::timer();
        return;
    }

    // 来自 U 态：必须是 oslab_space_execute 正在运行用户程序。
    if !ACTIVE.load(Relaxed) {
        trap_stop(f);
    }

    match f.scause {
        // U 态 ecall 且调用号为 93：exit。
        8 if f.x[17] == 93 => {
            if crate::task::current_id().is_some() {
                let code = f.x[10] & 0xff;
                let result = if code <= i32::MAX as usize {
                    code as i64
                } else {
                    -22
                };
                crate::task::finish_current(result, 1);
            } else {
                let code = f.x[10];
                let result = if code <= i32::MAX as usize {
                    code as i64
                } else {
                    -22
                };
                finish(f, result);
            }
        }

        8 if f.x[17] == crate::abi::SYS_YIELD
            && crate::task::current_id().is_some() =>
        {
            f.x[10] = 0;
            f.sepc = f.sepc.wrapping_add(4);
            crate::task::yield_current();
        }

        // 其他 ecall：ELF 任务支持 write(64)，其余返回 -38。
        8 => {
            let result = match (crate::task::current_id(), f.x[17]) {
                (Some(_), crate::abi::SYS_WRITE) => {
                    crate::task::write(f.x[10], f.x[11], f.x[12])
                        .map(|n| n as i64)
                }
                (Some(_), crate::abi::SYS_SLEEP) => {
                    crate::sleep::sleep(f.x[10], f.x[11])
                        .map(|n| n as i64)
                }
                (Some(_), crate::abi::SYS_READ) => {
                    crate::stdio::read_stdin(f.x[10], f.x[11], f.x[12])
                        .map(|n| n as i64)
                }
                (Some(_), crate::abi::SYS_FILE_CREATE)
                | (Some(_), crate::abi::SYS_FILE_DELETE)
                | (Some(_), crate::abi::SYS_FILE_READ)
                | (Some(_), crate::abi::SYS_FILE_WRITE)
                | (Some(_), crate::abi::SYS_FILE_NEXT)
                | (Some(_), crate::abi::SYS_FILE_STAT)
                | (Some(_), crate::abi::SYS_FILE_RENAME) => {
                    crate::minifs_user::dispatch(
                        f.x[17],
                        [
                            f.x[10],
                            f.x[11],
                            f.x[12],
                            f.x[13],
                        ],
                    )
                    .map(|n| n as i64)
                }
                (Some(id), crate::abi::SYS_BRK) => {
                    match crate::task::address_space(id) {
                        Some(space) => Ok(
                            crate::oslab_space_brk(space, f.x[10] as u64) as i64
                        ),
                        None => Err(crate::abi::EFAULT),
                    }
                }
                (Some(_), crate::abi::SYS_SPAWN) => {
                    crate::spawn::sys_spawn([
                        f.x[10],
                        f.x[11],
                        f.x[12],
                        f.x[13],
                        f.x[14],
                    ])
                }
                (Some(id), crate::abi::SYS_MQ_CREATE) => {
                    crate::mq::result(crate::mq::sys_create(id))
                }
                (Some(id), crate::abi::SYS_MQ_SEND) => {
                    match crate::task::address_space(id) {
                        Some(space) => crate::mq::result(
                            crate::mq::sys_send(
                                space,
                                id,
                                f.x[10] as u64,
                                f.x[11] as u64,
                            )
                        ),
                        None => Err(crate::abi::EFAULT),
                    }
                }
                (Some(id), crate::abi::SYS_MQ_RECV) => {
                    match crate::task::address_space(id) {
                        Some(space) => crate::mq::result(
                            crate::mq::sys_recv(
                                space,
                                f.x[10] as u64,
                                f.x[11] as u64,
                            )
                        ),
                        None => Err(crate::abi::EFAULT),
                    }
                }
                (Some(id), crate::abi::SYS_MQ_DESTROY) => {
                    crate::mq::result(
                        crate::mq::sys_destroy(id, f.x[10] as u64)
                    )
                }
                _ => Err(crate::abi::ENOSYS),
            };

            f.x[10] = match result {
                Ok(n) => n as usize,
                Err(errno) => (-(errno as isize)) as usize,
            };
            // ecall 占 4 字节，返回用户态后执行下一条指令。
            f.sepc = f.sepc.wrapping_add(4);
        }

        // 用户态时钟中断：检查时间片是否到期，必要时记下抢占请求。
        SCAUSE_TIMER => {
            crate::sleep::timer();
        }

        // 用户态同步异常：以 -14 结束本次执行。
        cause if cause & (1usize << 63) == 0 => {
            if crate::task::current_id().is_some() {
                crate::task::finish_current(-14, 2);
            } else {
                finish(f, -14);
            }
        }

        _ => trap_stop(f),
    }
}

/// 陷阱恢复现场前调用。只有本次要返回用户态时，才检查并执行时钟抢占。
#[unsafe(no_mangle)]
extern "C" fn pre_user_return(f: &mut Frame) {
    // sstatus 第 8 位是 SPP：0 表示原来在用户态，1 表示原来在内核态。
    if f.sstatus & (1 << 8) == 0 {
        crate::sleep::before_user_return();
    }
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

//实验四

mod pages {
    // 从课程目录引入建立页池映射的代码。
    include!(concat!(
        env!("OSLAB_TEACHING_DIR"),
        "/pages-rust.rs"
    ));
}

fn kernel_ptr(pa: u64) -> *mut u8 {
    let in_pool = (0x8602_3000..0x9000_0000).contains(&pa);
    // 低 12 位不为 0 说明不是页首。
    if !in_pool || pa & 4095 != 0 {
        return core::ptr::null_mut();
    }
    // 加上高半区偏移，把物理页首换算成内核指针。
    (pa + 0xffff_ffbf_8000_0000) as *mut u8
}

const POOL_START: u64 = 0x8602_3000;
const POOL_END: u64 = 0x9000_0000;
const PAGE_SIZE: u64 = 4096;
const POOL_PAGES: usize = 40925;

struct PagePool {
    owner: [u32; POOL_PAGES],
    next: usize,
}

static PAGE_POOL: runtime::KernelCell<PagePool> = runtime::KernelCell::new(PagePool {
    owner: [0; POOL_PAGES],
    next: 0,
});

#[unsafe(no_mangle)]
pub extern "C" fn oslab_page_alloc(physical: *mut u64) -> i32 {
    if physical.is_null() || (physical as usize) & 7 != 0 {
        return -22;
    }

    let index = PAGE_POOL.with(|pool| {
        for offset in 0..POOL_PAGES {
            let i = (pool.next + offset) % POOL_PAGES;
            if pool.owner[i] == 0 {
                pool.owner[i] = 1;
                pool.next = (i + 1) % POOL_PAGES;
                return Some(i);
            }
        }
        None
    });

    let Some(index) = index else {
        return -12;
    };

    let pa = POOL_START + index as u64 * PAGE_SIZE;
    let ptr = kernel_ptr(pa);

    if ptr.is_null() {
        PAGE_POOL.with(|pool| {
            pool.owner[index] = 0;
        });
        return -22;
    }

    unsafe {
        core::ptr::write_bytes(ptr, 0, PAGE_SIZE as usize);
        physical.write(pa);
    }

    0
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_page_free(physical: u64) -> i32 {
    if physical & 4095 != 0 || physical < POOL_START || physical >= POOL_END {
        return -22;
    }

    let index = ((physical - POOL_START) / PAGE_SIZE) as usize;
    if index >= POOL_PAGES {
        return -22;
    }

    PAGE_POOL.with(|pool| {
        if pool.owner[index] != 1 {
            return -22;
        }
        pool.owner[index] = 0;
        0
    })
}

const SPACE_MAGIC: u64 = 0x5350_4143_4531;
const KERNEL_VA_OFFSET: u64 = 0xffff_ffbf_8000_0000;

// 经过实验五编辑

#[repr(C)]
struct AddressSpace {
    magic: u64,
    root_pa: u64,
    task_owned: bool,
    brk_initial: u64,
    brk_current: u64,
}

pub(crate) fn space_satp(space: *mut core::ffi::c_void) -> Option<usize> {
    if space.is_null() || (space as usize) & 7 != 0 {
        return None;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return None;
    }

    Some((8usize << 60) | ((root_pa >> 12) as usize))
}

// 任务地址空间的标记和释放

fn mark_task_space(space: *mut core::ffi::c_void) {
    if space.is_null() {
        return;
    }
    unsafe {
        (*(space as *mut AddressSpace)).task_owned = true;
    }
}

fn release_task_space(space: *mut core::ffi::c_void) -> i32 {
    if space.is_null() {
        return -22;
    }
    // 任务已结束，允许 destroy 正常回收这张空间。
    unsafe {
        (*(space as *mut AddressSpace)).task_owned = false;
    }
    oslab_space_destroy(space)
}

unsafe extern "C" {
    static mut __boot_page_tables_start: u8;
}

fn boot_root_pa() -> u64 {
    unsafe {
        (&raw const __boot_page_tables_start) as usize as u64 - KERNEL_VA_OFFSET
    }
}

fn pool_index(pa: u64) -> Option<usize> {
    if pa & 4095 != 0 || pa < POOL_START || pa >= POOL_END {
        return None;
    }
    let index = ((pa - POOL_START) / PAGE_SIZE) as usize;
    if index < POOL_PAGES {
        Some(index)
    } else {
        None
    }
}

fn alloc_table_page() -> Result<u64, i32> {
    let mut pa: u64 = 0;
    let rc = oslab_page_alloc(&raw mut pa);
    if rc != 0 {
        return Err(rc);
    }

    let Some(index) = pool_index(pa) else {
        let _ = oslab_page_free(pa);
        return Err(-22);
    };

    let marked = PAGE_POOL.with(|pool| {
        if pool.owner[index] == 1 {
            pool.owner[index] = 2;
            true
        } else {
            false
        }
    });

    if !marked {
        let _ = oslab_page_free(pa);
        return Err(-22);
    }

    Ok(pa)
}

fn free_table_page(pa: u64) -> i32 {
    let Some(index) = pool_index(pa) else {
        return -22;
    };

    let ok = PAGE_POOL.with(|pool| {
        if pool.owner[index] == 2 {
            pool.owner[index] = 1;
            true
        } else {
            false
        }
    });

    if ok {
        oslab_page_free(pa)
    } else {
        -22
    }
}

fn pte_pa(pte: u64) -> u64 {
    ((pte >> 10) & 0x0000_0fff_ffff_ffff) << 12
}

fn ensure_table(parent: *mut u64, index: usize) -> Result<*mut u64, i32> {
    let entry = unsafe { parent.add(index).read_volatile() };

    if entry != 0 {
        if entry & 0xe != 0 {
            return Err(-17);
        }
        let child = kernel_ptr(pte_pa(entry)) as *mut u64;
        return if child.is_null() {
            Err(-22)
        } else {
            Ok(child)
        };
    }

    let pa = alloc_table_page()?;
    let child = kernel_ptr(pa) as *mut u64;
    if child.is_null() {
        let _ = free_table_page(pa);
        return Err(-22);
    }

    unsafe {
        parent
            .add(index)
            .write_volatile(((pa >> 12) << 10) | 1);
    }
    Ok(child)
}

fn map_device_page(root: *mut u64, va: u64, pa: u64) -> Result<(), i32> {
    let i2 = ((va >> 30) & 0x1ff) as usize;
    let i1 = ((va >> 21) & 0x1ff) as usize;
    let i0 = ((va >> 12) & 0x1ff) as usize;

    let l1 = ensure_table(root, i2)?;
    let l0 = ensure_table(l1, i1)?;

    let old = unsafe { l0.add(i0).read_volatile() };
    if old != 0 {
        return Err(-17);
    }

    unsafe {
        l0.add(i0)
            .write_volatile(((pa >> 12) << 10) | 0xc7);
    }
    Ok(())
}

fn free_low_tables(root: *mut u64) {
    for i in 0..256 {
        let entry = unsafe { root.add(i).read_volatile() };
        if entry == 0 {
            continue;
        }

        if entry & 0xe == 0 {
            let child_pa = pte_pa(entry);
            let child = kernel_ptr(child_pa) as *mut u64;

            unsafe {
                root.add(i).write_volatile(0);
            }

            if !child.is_null() {
                free_low_tables(child);
            }
            let _ = free_table_page(child_pa);
        } else {
            unsafe {
                root.add(i).write_volatile(0);
            }
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_create(
    space: *mut *mut core::ffi::c_void,
) -> i32 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let Ok(layout) = core::alloc::Layout::from_size_align(
        core::mem::size_of::<AddressSpace>(),
        8,
    ) else {
        return -22;
    };

    let Ok(handle_mem) = heap::fallible_allocate(layout) else {
        return -12;
    };

    let root_pa = match alloc_table_page() {
        Ok(pa) => pa,
        Err(rc) => {
            unsafe { heap::deallocate(handle_mem, layout) };
            return rc;
        }
    };

    let root = kernel_ptr(root_pa) as *mut u64;
    if root.is_null() {
        let _ = free_table_page(root_pa);
        unsafe { heap::deallocate(handle_mem, layout) };
        return -22;
    }

    let boot_root = (&raw const __boot_page_tables_start) as *const u64;

    unsafe {
        for i in 256..260 {
            root.add(i)
                .write_volatile(boot_root.add(i).read_volatile());
        }
    }

    if let Err(rc) = map_device_page(root, 0x1000_0000, 0x1000_0000) {
        free_low_tables(root);
        let _ = free_table_page(root_pa);
        unsafe { heap::deallocate(handle_mem, layout) };
        return rc;
    }

    if let Err(rc) = map_device_page(root, 0x0010_1000, 0x0010_1000) {
        free_low_tables(root);
        let _ = free_table_page(root_pa);
        unsafe { heap::deallocate(handle_mem, layout) };
        return rc;
    }

     let handle = handle_mem.as_ptr() as *mut AddressSpace;
    unsafe {
        (*handle).magic = SPACE_MAGIC;
        (*handle).root_pa = root_pa;
        (*handle).task_owned = false;
        (*handle).brk_initial = 0;
        (*handle).brk_current = 0;
        space.write(handle.cast());
    }

    0
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_activate(
    space: *mut core::ffi::c_void,
) -> i32 {
    let root_pa = if space.is_null() {
        // 传空指针时切回启动根表
        boot_root_pa()
    } else {
        if (space as usize) & 7 != 0 {
            return -22;
        }

        let handle = space as *const AddressSpace;
        let magic = unsafe { (*handle).magic };
        let root = unsafe { (*handle).root_pa };

        if magic != SPACE_MAGIC
            || root & 4095 != 0
            || root < POOL_START
            || root >= POOL_END
        {
            return -22;
        }

        root
    };

    // MODE = 8 选择 Sv39，ASID = 0，低 44 位写根表物理页号
    let new_satp = (8u64 << 60) | (root_pa >> 12);

    let old_satp: u64;
    unsafe {
        core::arch::asm!("csrr {}, satp", out(reg) old_satp);
    }

    // 根没有变化时，不刷新已有地址翻译
    if old_satp == new_satp {
        return 0;
    }

    unsafe {
        core::arch::asm!(
            "csrw satp, {}",
            "sfence.vma zero, zero",
            in(reg) new_satp
        );
    }

    0
}

fn destroy_tables(table: *mut u64, space_id: u32, is_root: bool) {
    // 根表只清理低 256 项，避免影响 256..260 共享内核映射；
    // 下级页表必须扫描全部 512 项，用户栈位于 L1 的第 511 项。
    let limit = if is_root { 256 } else { 512 };

    for i in 0..limit {
        let entry = unsafe { table.add(i).read_volatile() };
        if entry == 0 {
            continue;
        }

        if entry & 0xe == 0 {
            // 指向下一级页表
            let child_pa = pte_pa(entry);
            let child = kernel_ptr(child_pa) as *mut u64;

            unsafe {
                table.add(i).write_volatile(0);
            }

            if !child.is_null() {
                destroy_tables(child, space_id, false);
            }
            let _ = free_table_page(child_pa);
        } else {
            // 叶项
            let pa = pte_pa(entry);

            unsafe {
                table.add(i).write_volatile(0);
            }

            if let Some(index) = pool_index(pa) {
                let _ = PAGE_POOL.with(|pool| {
                    if pool.owner[index] == space_id {
                        pool.owner[index] = 0;
                    }
                });
            }
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_destroy(
    space: *mut core::ffi::c_void,
) -> i32 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    // 任务持有的空间只能由 task_join 在切回内核页表后回收。
    if unsafe { (*handle).task_owned } {
        return -1;
    }

    // 当前正在使用的空间不能销毁
    let current_satp: u64;
    unsafe {
        core::arch::asm!("csrr {}, satp", out(reg) current_satp);
    }
    let current_root = (current_satp & ((1u64 << 44) - 1)) << 12;
    if current_root == root_pa {
        return -16;
    }

    let root = kernel_ptr(root_pa) as *mut u64;
    if root.is_null() {
        return -22;
    }

    // 清理页表前先让旧翻译失效
    unsafe {
        core::arch::asm!("sfence.vma zero, zero");
    }

    let space_id = (root_pa >> 12) as u32;
    destroy_tables(root, space_id, true);

    let _ = free_table_page(root_pa);

    let Ok(layout) = core::alloc::Layout::from_size_align(
        core::mem::size_of::<AddressSpace>(),
        8,
    ) else {
        return -22;
    };

    if let Some(ptr) = core::ptr::NonNull::new(space as *mut u8) {
        unsafe {
            heap::deallocate(ptr, layout);
        }
    }

    0
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_lookup(
    space: *mut core::ffi::c_void,
    va: u64,
    mapping: *mut lab_api::OslabMapping,
) -> i32 {
    if space.is_null()
        || (space as usize) & 7 != 0
        || mapping.is_null()
        || (mapping as usize) & 7 != 0
    {
        return -22;
    }

    // 用户虚拟地址范围：[0x10000, 0x3fffff0000)
    if va < 0x10000 || va >= 0x3fffff_0000 {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    let root = kernel_ptr(root_pa) as *const u64;
    if root.is_null() {
        return -22;
    }

    let i2 = ((va >> 30) & 0x1ff) as usize;
    let i1 = ((va >> 21) & 0x1ff) as usize;
    let i0 = ((va >> 12) & 0x1ff) as usize;

    // L2
    let e2 = unsafe { root.add(i2).read_volatile() };
    if e2 & 1 == 0 {
        return -2;
    }
    if e2 & 0xe != 0 {
        return -22;
    }

    let l1 = kernel_ptr(pte_pa(e2)) as *const u64;
    if l1.is_null() {
        return -22;
    }

    // L1
    let e1 = unsafe { l1.add(i1).read_volatile() };
    if e1 & 1 == 0 {
        return -2;
    }
    if e1 & 0xe != 0 {
        return -22;
    }

    let l0 = kernel_ptr(pte_pa(e1)) as *const u64;
    if l0.is_null() {
        return -22;
    }

    // L0：私有用户页表只在这一级接受叶项
    let e0 = unsafe { l0.add(i0).read_volatile() };
    if e0 & 1 == 0 {
        return -2;
    }
    if e0 & 0xe == 0 {
        return -22;
    }

    // W 为 1 时 R 必须为 1
    if e0 & (1 << 2) != 0 && e0 & (1 << 1) == 0 {
        return -22;
    }

    let mut permissions = 0u64;
    if e0 & (1 << 1) != 0 {
        permissions |= 1; // R
    }
    if e0 & (1 << 2) != 0 {
        permissions |= 2; // W
    }
    if e0 & (1 << 3) != 0 {
        permissions |= 4; // X
    }
    if e0 & (1 << 4) != 0 {
        permissions |= 8; // U
    }

    let physical = pte_pa(e0) + (va & 0xfff);

    unsafe {
        mapping.write(lab_api::OslabMapping {
            physical,
            permissions,
            page_bytes: 4096,
        });
    }

    0
}

fn ensure_table_tracked(
    parent: *mut u64,
    index: usize,
    created: &mut [(*mut u64, usize, u64); 2],
    created_len: &mut usize,
) -> Result<*mut u64, i32> {
    let entry = unsafe { parent.add(index).read_volatile() };

    if entry != 0 {
        if entry & 1 == 0 || entry & 0xe != 0 {
            return Err(-22);
        }
        let child = kernel_ptr(pte_pa(entry)) as *mut u64;
        return if child.is_null() {
            Err(-22)
        } else {
            Ok(child)
        };
    }

    if *created_len >= created.len() {
        return Err(-12);
    }

    let pa = alloc_table_page()?;
    let child = kernel_ptr(pa) as *mut u64;
    if child.is_null() {
        let _ = free_table_page(pa);
        return Err(-22);
    }

    unsafe {
        parent
            .add(index)
            .write_volatile(((pa >> 12) << 10) | 1);
    }

    created[*created_len] = (parent, index, pa);
    *created_len += 1;
    Ok(child)
}

fn rollback_tables(
    created: &[(*mut u64, usize, u64); 2],
    created_len: usize,
) {
    for i in (0..created_len).rev() {
        let (parent, index, _) = created[i];
        unsafe {
            parent.add(index).write_volatile(0);
        }
    }

    unsafe {
        core::arch::asm!("fence rw, rw", "sfence.vma zero, zero");
    }

    for i in (0..created_len).rev() {
        let (_, _, pa) = created[i];
        let _ = free_table_page(pa);
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_map(
    space: *mut core::ffi::c_void,
    va: u64,
    pa: u64,
    permissions: u64,
) -> i32 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    // 用户页必须是页首，且在用户地址范围内
    if va & 4095 != 0 || va < 0x10000 || va >= 0x3fffff_0000 {
        return -22;
    }

    // UART、RTC 保留页不能映射用户页
    if va == 0x1000_0000 || va == 0x0010_1000 {
        return -17;
    }

    // 物理页必须来自页池
    let Some(pa_idx) = pool_index(pa) else {
        return -22;
    };

    // 物理页当前必须归调用者持有
    let owned = PAGE_POOL.with(|pool| pool.owner[pa_idx] == 1);
    if !owned {
        return -22;
    }

    // 权限只允许低四位；必须有 U；至少一种访问权限；W 要有 R
    if permissions & !0xf_u64 != 0
        || permissions & 8 == 0
        || permissions & 0x7 == 0
        || (permissions & 2 != 0 && permissions & 1 == 0)
    {
        return -22;
    }

    let root = kernel_ptr(root_pa) as *mut u64;
    if root.is_null() {
        return -22;
    }

    let i2 = ((va >> 30) & 0x1ff) as usize;
    let i1 = ((va >> 21) & 0x1ff) as usize;
    let i0 = ((va >> 12) & 0x1ff) as usize;

    let mut created = [(core::ptr::null_mut::<u64>(), 0usize, 0u64); 2];
    let mut created_len = 0usize;

    let l1 = match ensure_table_tracked(
        root,
        i2,
        &mut created,
        &mut created_len,
    ) {
        Ok(p) => p,
        Err(rc) => {
            rollback_tables(&created, created_len);
            return rc;
        }
    };

    let l0 = match ensure_table_tracked(
        l1,
        i1,
        &mut created,
        &mut created_len,
    ) {
        Ok(p) => p,
        Err(rc) => {
            rollback_tables(&created, created_len);
            return rc;
        }
    };

    let existing = unsafe { l0.add(i0).read_volatile() };
    if existing != 0 {
        rollback_tables(&created, created_len);
        return -17;
    }

    // 课程权限位转硬件 PTE 低八位：V | R | W | X | U | A | D
    let mut hw_flags = 1u64 | (permissions << 1) | 0x40;
    if permissions & 2 != 0 {
        hw_flags |= 0x80;
    }

    let pte = ((pa >> 12) << 10) | hw_flags;

    unsafe {
        l0.add(i0).write_volatile(pte);
        core::arch::asm!("fence rw, rw", "sfence.vma zero, zero");
    }

    let space_id = (root_pa >> 12) as u32;
    let transferred = PAGE_POOL.with(|pool| {
        if pool.owner[pa_idx] == 1 {
            pool.owner[pa_idx] = space_id;
            true
        } else {
            false
        }
    });

    if !transferred {
        unsafe {
            l0.add(i0).write_volatile(0);
            core::arch::asm!("fence rw, rw", "sfence.vma zero, zero");
        }
        rollback_tables(&created, created_len);
        return -22;
    }

    0
}

fn table_is_empty(table: *const u64) -> bool {
    for i in 0..512 {
        let entry = unsafe { table.add(i).read_volatile() };
        if entry != 0 {
            return false;
        }
    }
    true
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_unmap(
    space: *mut core::ffi::c_void,
    va: u64,
    physical: *mut u64,
) -> i32 {
    if space.is_null()
        || (space as usize) & 7 != 0
        || physical.is_null()
        || (physical as usize) & 7 != 0
    {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    // 撤销必须是页首地址，且在用户地址范围内
    if va & 4095 != 0 || va < 0x10000 || va >= 0x3fffff_0000 {
        return -22;
    }

    // UART、RTC 保留页不能撤销给调用者
    if va == 0x1000_0000 || va == 0x0010_1000 {
        return -17;
    }

    let root = kernel_ptr(root_pa) as *mut u64;
    if root.is_null() {
        return -22;
    }

    let i2 = ((va >> 30) & 0x1ff) as usize;
    let i1 = ((va >> 21) & 0x1ff) as usize;
    let i0 = ((va >> 12) & 0x1ff) as usize;

    // L2
    let e2 = unsafe { root.add(i2).read_volatile() };
    if e2 & 1 == 0 {
        return -2;
    }
    if e2 & 0xe != 0 {
        return -22;
    }

    let l1 = kernel_ptr(pte_pa(e2)) as *mut u64;
    if l1.is_null() {
        return -22;
    }

    // L1
    let e1 = unsafe { l1.add(i1).read_volatile() };
    if e1 & 1 == 0 {
        return -2;
    }
    if e1 & 0xe != 0 {
        return -22;
    }

    let l0 = kernel_ptr(pte_pa(e1)) as *mut u64;
    if l0.is_null() {
        return -22;
    }

    // L0：必须是有效叶项
    let e0 = unsafe { l0.add(i0).read_volatile() };
    if e0 & 1 == 0 {
        return -2;
    }
    if e0 & 0xe == 0 {
        return -22;
    }
    if e0 & (1 << 4) == 0 {
        return -22;
    }
    if e0 & (1 << 2) != 0 && e0 & (1 << 1) == 0 {
        return -22;
    }

    let data_pa = pte_pa(e0);
    let Some(data_idx) = pool_index(data_pa) else {
        return -22;
    };

    let space_id = (root_pa >> 12) as u32;
    let owned = PAGE_POOL.with(|pool| pool.owner[data_idx] == space_id);
    if !owned {
        return -22;
    }

    // 清除叶项
    unsafe {
        l0.add(i0).write_volatile(0);
    }

    // 如果 L0 已空，从 L1 断开；如果 L1 也空，从根表断开
    let mut free_l0 = 0u64;
    let mut free_l1 = 0u64;

    if table_is_empty(l0) {
        free_l0 = pte_pa(e1);
        unsafe {
            l1.add(i1).write_volatile(0);
        }

        if table_is_empty(l1) {
            free_l1 = pte_pa(e2);
            unsafe {
                root.add(i2).write_volatile(0);
            }
        }
    }

    // 先同步地址翻译，再归还页表页和数据页归属
    unsafe {
        core::arch::asm!("fence rw, rw", "sfence.vma zero, zero");
    }

    if free_l0 != 0 {
        let _ = free_table_page(free_l0);
    }
    if free_l1 != 0 {
        let _ = free_table_page(free_l1);
    }

    // 把数据页归属改回调用者
    PAGE_POOL.with(|pool| {
        pool.owner[data_idx] = 1;
    });

    // 成功后才写输出参数
    unsafe {
        physical.write(data_pa);
    }

    0
}

fn rollback_zeroed_range(
    space: *mut core::ffi::c_void,
    va: u64,
    mapped_pages: u64,
) {
    let mut mapping = lab_api::OslabMapping {
        physical: 0,
        permissions: 0,
        page_bytes: 0,
    };

    for i in (0..mapped_pages).rev() {
        let addr = va + i * 4096;

        if oslab_space_lookup(space, addr, &raw mut mapping) == 0 {
            let mut pa: u64 = 0;
            if oslab_space_unmap(space, addr, &raw mut pa) == 0 {
                let _ = oslab_page_free(pa);
            }
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_map_zeroed_range(
    space: *mut core::ffi::c_void,
    va: u64,
    pages: u64,
    permissions: u64,
) -> i32 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    // 权限只允许低四位；必须有 U；至少一种访问权限；W 要有 R
    if permissions & !0xf_u64 != 0
        || permissions & 8 == 0
        || permissions & 0x7 == 0
        || (permissions & 2 != 0 && permissions & 1 == 0)
    {
        return -22;
    }

    // 页数为 0 时直接成功
    if pages == 0 {
        return 0;
    }

    // 起点必须是页首，且在用户地址范围内
    if va & 4095 != 0 || va < 0x10000 || va >= 0x3fffff_0000 {
        return -22;
    }

    // 防止页数乘 4096 溢出，同时检查终点不越过用户地址上界
    let max_pages = (0x3fffff_0000 - va) / 4096;
    if pages > max_pages {
        return -22;
    }

    let end_va = va + pages * 4096;

    // 区间不能覆盖 UART、RTC 保留页
    if (va <= 0x1000_0000 && 0x1000_0000 < end_va)
        || (va <= 0x0010_1000 && 0x0010_1000 < end_va)
    {
        return -17;
    }

    // 先检查整个区间没有旧映射
    let mut mapping = lab_api::OslabMapping {
        physical: 0,
        permissions: 0,
        page_bytes: 0,
    };

    for i in 0..pages {
        let addr = va + i * 4096;
        match oslab_space_lookup(space, addr, &raw mut mapping) {
            -2 => {}
            0 => return -17,
            rc => return rc,
        }
    }

    // 逐页分配清零物理页并映射
    let mut mapped_pages: u64 = 0;

    for i in 0..pages {
        let addr = va + i * 4096;

        let mut pa: u64 = 0;
        let rc = oslab_page_alloc(&raw mut pa);
        if rc != 0 {
            rollback_zeroed_range(space, va, mapped_pages);
            return rc;
        }

        let rc = oslab_space_map(space, addr, pa, permissions);
        if rc != 0 {
            let _ = oslab_page_free(pa);
            rollback_zeroed_range(space, va, mapped_pages);
            return rc;
        }

        mapped_pages += 1;
    }

    0
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_copy_in(
    space: *mut core::ffi::c_void,
    destination: *mut core::ffi::c_void,
    user_va: u64,
    length: u64,
) -> i64 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    // 长度为 0 时不访问数据指针
    if length == 0 {
        return 0;
    }

    // 长度必须能放进有符号 64 位返回值
    if length > i64::MAX as u64 {
        return -75;
    }

    if destination.is_null() {
        return -22;
    }

    // 计算结束地址（不含），检查加法溢出
    let Some(end_va) = user_va.checked_add(length) else {
        return -75;
    };

    // 整个用户区间必须在用户地址范围内
    if user_va < 0x10000 || end_va > 0x3fffff_0000 {
        return -14;
    }

    let mut mapping = lab_api::OslabMapping {
        physical: 0,
        permissions: 0,
        page_bytes: 0,
    };

    // 第一遍：检查所有覆盖到的用户页都有 U 和 R 权限
    let mut page = user_va & !4095;
    while page < end_va {
        let rc = oslab_space_lookup(space, page, &raw mut mapping);
        if rc != 0 {
            return -14;
        }

        // 必须有 U 和 R
        if mapping.permissions & 8 == 0 || mapping.permissions & 1 == 0 {
            return -14;
        }

        page += 4096;
    }

    // 第二遍：按页复制
    let mut dst = destination as *mut u8;
    let mut cur_va = user_va;
    let mut left = length;

    while left > 0 {
        let rc = oslab_space_lookup(space, cur_va, &raw mut mapping);
        if rc != 0 {
            return -14;
        }

        let offset = cur_va & 4095;
        let mut step = 4096 - offset;
        if step > left {
            step = left;
        }

        // mapping.physical 包含页内偏移，先退回页首
        let page_pa = mapping.physical - offset;
        let base = kernel_ptr(page_pa) as *mut u8;
        if base.is_null() {
            return -14;
        }

        unsafe {
            core::ptr::copy_nonoverlapping(
                base.add(offset as usize),
                dst,
                step as usize,
            );
        }

        dst = unsafe { dst.add(step as usize) };
        cur_va += step;
        left -= step;
    }

    length as i64
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_copy_out(
    space: *mut core::ffi::c_void,
    user_va: u64,
    source: *const core::ffi::c_void,
    length: u64,
) -> i64 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    // 长度为 0 时不访问数据指针
    if length == 0 {
        return 0;
    }

    if length > i64::MAX as u64 {
        return -75;
    }

    if source.is_null() {
        return -22;
    }

    let Some(end_va) = user_va.checked_add(length) else {
        return -75;
    };

    if user_va < 0x10000 || end_va > 0x3fffff_0000 {
        return -14;
    }

    let mut mapping = lab_api::OslabMapping {
        physical: 0,
        permissions: 0,
        page_bytes: 0,
    };

    // 第一遍：检查所有覆盖到的用户页都有 U 和 W 权限
    let mut page = user_va & !4095;
    while page < end_va {
        let rc = oslab_space_lookup(space, page, &raw mut mapping);
        if rc != 0 {
            return -14;
        }

        if mapping.permissions & 8 == 0 || mapping.permissions & 2 == 0 {
            return -14;
        }

        page += 4096;
    }

    // 第二遍：按页写入
    let mut src = source as *const u8;
    let mut cur_va = user_va;
    let mut left = length;

    while left > 0 {
        let rc = oslab_space_lookup(space, cur_va, &raw mut mapping);
        if rc != 0 {
            return -14;
        }

        let offset = cur_va & 4095;
        let mut step = 4096 - offset;
        if step > left {
            step = left;
        }

        let page_pa = mapping.physical - offset;
        let base = kernel_ptr(page_pa) as *mut u8;
        if base.is_null() {
            return -14;
        }

        unsafe {
            core::ptr::copy_nonoverlapping(
                src,
                base.add(offset as usize),
                step as usize,
            );
        }

        src = unsafe { src.add(step as usize) };
        cur_va += step;
        left -= step;
    }

    length as i64
}

// 实验三（续）
// 接通 oslab_space_execute 接口

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_execute(
    space: *mut core::ffi::c_void,
    entry: u64,
    sp: u64,
    out: *mut lab_api::OslabUserResult,
) -> i32 {
    // 校验地址空间句柄。
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let handle = space as *const AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }
    if kernel_ptr(root_pa).is_null() {
        return -22;
    }

    // 校验结果区、入口和用户栈顶。
    if out.is_null() || (out as usize) & 7 != 0 {
        return -22;
    }
    if entry < 0x10000 || entry >= 0x3fffff_0000 || entry & 1 != 0 {
        return -22;
    }
    if sp < 0x10000 || sp > 0x3fffff_0000 || sp & 15 != 0 {
        return -22;
    }

    // 防止嵌套执行。
    if ACTIVE.swap(true, Acquire) {
        return -16;
    }

    // MODE=8 选择 Sv39，低 44 位为根表物理页号。
    let satp = (8usize << 60) | ((root_pa >> 12) as usize);

    // 陷阱栈顶取数组末端。
    let top = (&raw mut TRAP_STACK) as usize + core::mem::size_of::<TrapStack>();

    // 短程序练习不接收 argv；ELF 任务的 a1 指向栈上的 argv[0]。
    let argv = if crate::task::current_id().is_some() {
        sp as usize + 8
    } else {
        0
    };

    let status = unsafe {
        enter_user(
            satp,
            entry as usize,
            sp as usize,
            top,
            &raw mut SAVED,
            argv,
        )
    };

    unsafe {
        out.write(lab_api::OslabUserResult {
            status,
            reason: if status >= 0 { 1 } else { 2 },
        });
    }

    ACTIVE.store(false, Release);
    0
}

fn lab4_compare_spaces() -> i32 {
    let mut a: *mut core::ffi::c_void = core::ptr::null_mut();
    let mut b: *mut core::ffi::c_void = core::ptr::null_mut();

    let rc = oslab_space_create(&raw mut a);
    if rc != 0 {
        let _ = console::oslab_println!("create a rc={}", rc);
        return rc;
    }

    let rc = oslab_space_create(&raw mut b);
    if rc != 0 {
        let _ = console::oslab_println!("create b rc={}", rc);
        let _ = oslab_space_destroy(a);
        return rc;
    }

    let result = (|| -> i32 {
        if oslab_space_map_zeroed_range(a, 0x20000, 1, 11) != 0 {
            let _ = console::oslab_println!("map a 0x20000 failed");
            return -1;
        }
        if oslab_space_map_zeroed_range(b, 0x20000, 1, 11) != 0 {
            let _ = console::oslab_println!("map b 0x20000 failed");
            return -1;
        }

        let mut qa = lab_api::OslabMapping {
            physical: 0,
            permissions: 0,
            page_bytes: 0,
        };
        let mut qb = lab_api::OslabMapping {
            physical: 0,
            permissions: 0,
            page_bytes: 0,
        };

        if oslab_space_lookup(a, 0x20000, &raw mut qa) != 0 {
            let _ = console::oslab_println!("lookup a failed");
            return -1;
        }
        if oslab_space_lookup(b, 0x20000, &raw mut qb) != 0 {
            let _ = console::oslab_println!("lookup b failed");
            return -1;
        }

        if qa.physical == qb.physical {
            let _ = console::oslab_println!("A/B physical page is the same");
            return -1;
        }

        let x = b'A';
        let y = b'B';
        let mut p = 0u8;
        let mut q = 0u8;

        let n1 = oslab_space_copy_out(
            a,
            0x20000,
            (&raw const x) as *const core::ffi::c_void,
            1,
        );
        let n2 = oslab_space_copy_out(
            b,
            0x20000,
            (&raw const y) as *const core::ffi::c_void,
            1,
        );
        let n3 = oslab_space_copy_in(
            a,
            (&raw mut p) as *mut core::ffi::c_void,
            0x20000,
            1,
        );
        let n4 = oslab_space_copy_in(
            b,
            (&raw mut q) as *mut core::ffi::c_void,
            0x20000,
            1,
        );

        if n1 != 1 || n2 != 1 || n3 != 1 || n4 != 1 {
            let _ = console::oslab_println!(
                "copy counts: {},{},{},{}",
                n1,
                n2,
                n3,
                n4
            );
            return -1;
        }

        let _ = console::oslab_println!(
            "A 读到 {}，B 读到 {}",
            p as char,
            q as char
        );

        // 跨页复制演示：在 A 的 0x20000 页末放入 AB
        let ab = [b'A', b'B'];
        if oslab_space_copy_out(
            a,
            0x20ffe,
            ab.as_ptr() as *const core::ffi::c_void,
            2,
        ) != 2
        {
            return -1;
        }

        let wxyz = *b"WXYZ";
        let mut tail = [0u8; 2];

        // 情况1：第二页缺失
        let _ = console::oslab_println!("第二页缺失");
        let n = oslab_space_copy_out(
            a,
            0x20ffe,
            wxyz.as_ptr() as *const core::ffi::c_void,
            4,
        );
        let _ = oslab_space_copy_in(
            a,
            tail.as_mut_ptr() as *mut core::ffi::c_void,
            0x20ffe,
            2,
        );
        let _ = console::oslab_println!(
            "跨页失败 {}，前两个字节仍是 {}{}",
            n,
            tail[0] as char,
            tail[1] as char
        );

        // 情况2：第二页只读
        if oslab_space_map_zeroed_range(a, 0x21000, 1, 9) != 0 {
            let _ = console::oslab_println!("map a 0x21000 read-only failed");
            return -1;
        }

        let _ = console::oslab_println!("第二页只读");
        let n = oslab_space_copy_out(
            a,
            0x20ffe,
            wxyz.as_ptr() as *const core::ffi::c_void,
            4,
        );
        let _ = oslab_space_copy_in(
            a,
            tail.as_mut_ptr() as *mut core::ffi::c_void,
            0x20ffe,
            2,
        );
        let _ = console::oslab_println!(
            "跨页失败 {}，前两个字节仍是 {}{}",
            n,
            tail[0] as char,
            tail[1] as char
        );

        // 情况3：把第二页改成可写
        let mut second_pa: u64 = 0;
        if oslab_space_unmap(a, 0x21000, &raw mut second_pa) != 0 {
            let _ = console::oslab_println!("unmap a 0x21000 failed");
            return -1;
        }
        if oslab_space_map(a, 0x21000, second_pa, 11) != 0 {
            let _ = oslab_page_free(second_pa);
            let _ = console::oslab_println!("map a 0x21000 rw failed");
            return -1;
        }

        let n = oslab_space_copy_out(
            a,
            0x20ffe,
            wxyz.as_ptr() as *const core::ffi::c_void,
            4,
        );
        let mut got = [0u8; 4];
        let _ = oslab_space_copy_in(
            a,
            got.as_mut_ptr() as *mut core::ffi::c_void,
            0x20ffe,
            4,
        );

        if n != 4 {
            let _ = console::oslab_println!("跨页成功失败 n={}", n);
            return -1;
        }

        let _ = console::oslab_println!(
            "补上可写页后读到 {}{}{}{}",
            got[0] as char,
            got[1] as char,
            got[2] as char,
            got[3] as char
        );

        0
    })();

    let rd_a = oslab_space_destroy(a);
    let rd_b = oslab_space_destroy(b);

    if result != 0 || rd_a != 0 || rd_b != 0 {
        let _ = console::oslab_println!(
            "result={} destroy_a={} destroy_b={}",
            result,
            rd_a,
            rd_b
        );
        return if result != 0 { result } else { -1 };
    }

    0
}

// 实验五
#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_brk_init(
    space: *mut core::ffi::c_void,
    initial: u64,
) -> i32 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return -22;
    }

    let handle = space as *mut AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return -22;
    }

    if initial & 4095 != 0
        || initial < 0x10000
        || initial > 0x3ffffd_f000
    {
        return -22;
    }

    if unsafe { (*handle).brk_initial } != 0 {
        return -17;
    }

    unsafe {
        (*handle).brk_initial = initial;
        (*handle).brk_current = initial;
    }

    0
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_space_brk(
    space: *mut core::ffi::c_void,
    requested: u64,
) -> u64 {
    if space.is_null() || (space as usize) & 7 != 0 {
        return 0;
    }

    let handle = space as *mut AddressSpace;
    let magic = unsafe { (*handle).magic };
    let root_pa = unsafe { (*handle).root_pa };

    if magic != SPACE_MAGIC
        || root_pa & 4095 != 0
        || root_pa < POOL_START
        || root_pa >= POOL_END
    {
        return 0;
    }

    let initial = unsafe { (*handle).brk_initial };
    let old_break = unsafe { (*handle).brk_current };

    if initial == 0 {
        return 0;
    }

    if requested == 0 {
        return old_break;
    }

    if requested < initial || requested > 0x3ffffd_f000 {
        return old_break;
    }

    let old_end = (old_break + 4095) & !4095;
    let new_end = (requested + 4095) & !4095;

    if old_end < new_end {
        let pages = (new_end - old_end) / 4096;
        let rc = oslab_space_map_zeroed_range(space, old_end, pages, 11);
        if rc != 0 {
            return old_break;
        }
    } else if new_end < old_end {
        let mut va = new_end;
        while va < old_end {
            let mut pa: u64 = 0;
            let rc = oslab_space_unmap(space, va, &raw mut pa);
            if rc != 0 {
                return old_break;
            }
            let _ = oslab_page_free(pa);
            va += 4096;
        }
    }

    unsafe {
        (*handle).brk_current = requested;
    }

    requested
}

fn lab6_brk_shrink_check() -> i32 {
    let mut space: *mut core::ffi::c_void = core::ptr::null_mut();

    let rc = oslab_space_create(&raw mut space);
    if rc != 0 {
        let _ = console::oslab_println!("create={}", rc);
        return rc;
    }

    let rc = oslab_space_brk_init(space, 0x13000);
    if rc != 0 {
        let _ = console::oslab_println!("brk_init={}", rc);
        let _ = oslab_space_destroy(space);
        return rc;
    }

    let b = oslab_space_brk(space, 0x14011);
    if b != 0x14011 {
        let _ = console::oslab_println!("grow={:#x}", b);
        let _ = oslab_space_destroy(space);
        return -1;
    }

    let v1 = 0x5au8;
    let v2 = 0xa5u8;
    let n1 = oslab_space_copy_out(
        space,
        0x14000,
        (&raw const v1) as *const core::ffi::c_void,
        1,
    );
    let n2 = oslab_space_copy_out(
        space,
        0x14010,
        (&raw const v2) as *const core::ffi::c_void,
        1,
    );

    let b = oslab_space_brk(space, 0x14001);
    let mut r1 = 0u8;
    let n3 = oslab_space_copy_in(
        space,
        (&raw mut r1) as *mut core::ffi::c_void,
        0x14000,
        1,
    );

    let b2 = oslab_space_brk(space, 0x14000);
    let mut r2 = 0u8;
    let n4 = oslab_space_copy_in(
        space,
        (&raw mut r2) as *mut core::ffi::c_void,
        0x14000,
        1,
    );

    let _ = console::oslab_println!(
        "brk={:#x}->{:#x}->{:#x}",
        b,
        b,
        b2
    );
    let _ = console::oslab_println!(
        "write={} {} read_same_page={} value=0x{:x} read_unmapped={}",
        n1,
        n2,
        n3,
        r1,
        n4
    );

    let _ = oslab_space_destroy(space);
    0
}

fn try_pause() {
    let id = match unsafe { teaching::create(c"teaching/pause.elf", &[]) } {
        Ok(id) => id,
        Err(rc) => {
            let _ = console::oslab_println!("create: {}", rc);
            return;
        }
    };

    let rc = unsafe { lab_api::oslab_task_run_once() };
    if rc == 0 {
        let _ = console::oslab_println!("[内核] 第一次 run_once 已返回");
    } else {
        let _ = console::oslab_println!("run_once: {}", rc);
    }

    let (mut status, mut reason) = (-1, 0);
    let rc = unsafe {
        lab_api::oslab_task_join(id, &raw mut status, &raw mut reason)
    };

    let _ = console::oslab_println!(
        "[内核] join={} reason={} status={}",
        rc, reason, status
    );
}

#[allow(dead_code)]
fn oslab_judge() {
    unsafe {
        core::arch::asm!(
            "csrw stvec, {}",
            in(reg) trap_entry as *const () as usize
        );
        core::arch::asm!("csrw sscratch, zero");
    }

    let rc = unsafe { pages::map_pool() };
    if rc != 0 {
        let _ = console::oslab_println!("map_pool failed={}", rc);
        return;
    }

    unsafe {
        lab_api::oslab_judge_lab_1_testcase();
        lab_api::oslab_judge_lab_2_testcase();
        lab_api::oslab_judge_lab_3_testcase();
        lab_api::oslab_judge_lab_4_testcase();
        lab_api::oslab_judge_lab_5_testcase();
        lab_api::oslab_judge_lab_6_testcase();
    }

    crate::sleep::enable_preemption();

    unsafe {
        lab_api::oslab_judge_lab_7_testcase();
        lab_api::oslab_judge_lab_8_testcase();
        lab_api::oslab_judge_lab_9_testcase();
        lab_api::oslab_judge_lab_10_testcase();
        lab_api::oslab_judge_lab_11_testcase();
    }
}

/*fn run_shell() -> Result<(), i32> {
    let name = b"shell";
    let mut elf = core::ptr::null();
    let (mut len, mut id) = (0, 0);
    let arg = lab_api::OslabArgument {
        bytes: name.as_ptr(),
        length: 5,
    };
    let check = |rc: i32| if rc == 0 { Ok(()) } else { Err(rc) };
    let (mut status, mut reason) = (-1, 0);
    let owner = unsafe {
        check(lab_api::oslab_minifs_lookup(
            name.as_ptr(), 5, &mut elf, &mut len,
        ))?;
        check(lab_api::oslab_task_create_args(
            elf, len, 1, &arg, &mut id,
        ))?;
        let rc = lab_api::oslab_task_set_stdin_owner(id);
        check(lab_api::oslab_task_join(id, &mut status, &mut reason))?;
        rc
    };
    let _ = console::oslab_println!(
        "shell reason={} status={}", reason, status
    );
    check(owner)
}*/

fn run_shell() -> Result<(), i32> {
    let name = b"shell";
    let mut elf = core::ptr::null();
    let (mut len, mut id) = (0, 0);
    let arg = lab_api::OslabArgument {
        bytes: name.as_ptr(),
        length: 5,
    };
    let check = |rc: i32| if rc == 0 { Ok(()) } else { Err(rc) };
    let (mut status, mut reason) = (-1, 0);
    let owner = unsafe {
        check(lab_api::oslab_minifs_lookup(
            name.as_ptr(), 5, &mut elf, &mut len,
        ))?;
        check(lab_api::oslab_task_create_args(
            elf, len, 1, &arg, &mut id,
        ))?;
        let rc = lab_api::oslab_task_set_stdin_owner(id);
        check(lab_api::oslab_task_join(id, &mut status, &mut reason))?;
        rc
    };
    let _ = console::oslab_println!(
        "shell reason={} status={}", reason, status
    );
    check(owner)
}

/// 汇编启动时已启用 Sv39，准备好内核栈和内核堆。
/// 函数签名中的 `!` 表示它不会返回给启动代码。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 这里保留各实验的调试和评测调用，当前均以注释形式保留，不参与启动流程。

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
    
    // 实验三
    // run_s_timer_exercise();
    // 说明：陷阱入口安装已移到下方正常启动流程，在挂载镜像和进入 shell 前执行。

    // 实验四
    /*
    let rc = unsafe { pages::map_pool() };
    if rc == 0 {
        unsafe {
            lab_api::oslab_judge_lab_4_group_physical_pages_testcase();
            lab_api::oslab_judge_lab_3_testcase();
            lab_api::oslab_judge_lab_4_group_sv39_testcase();
        }

        let _ = lab4_compare_spaces();
        let first = kernel_ptr(0x8602_3000) as usize;
        let last = kernel_ptr(0x8fff_f000) as usize;
        let after_null = kernel_ptr(0x9000_0000).is_null();

        let _ = console::oslab_println!(
            "first={:#x} last={:#x} after_null={}",
            first,
            last,
            after_null
        );*/

        //unsafe {
            //pages::try_pages(kernel_ptr);
        //}
        //unsafe {
            //lab_api::oslab_judge_lab_4_group_physical_pages_testcase();
        //}

        /*let mut a: *mut core::ffi::c_void = core::ptr::null_mut();

        let r_create = unsafe { lab_api::oslab_space_create(&raw mut a) };
        let _ = console::oslab_println!("create={}", r_create);

        if r_create == 0 {
            let r_activate = unsafe { lab_api::oslab_space_activate(a) };
            let _ = console::oslab_println!("activate={}", r_activate);

            // 这一行是在新空间根表下打印，用来验证 UART 映射可用
            let _ = console::oslab_println!("in space a");

            // 当前空间还在使用，销毁应返回 -16
            let r_destroy_active = unsafe { lab_api::oslab_space_destroy(a) };
            let _ = console::oslab_println!(
                "destroy_active={}",
                r_destroy_active
            );

            // 切回启动根表
            let r_back =
                unsafe { lab_api::oslab_space_activate(core::ptr::null_mut()) };
            let _ = console::oslab_println!("back={}", r_back);

            // 此时可以销毁，应返回 0
            let r_destroy = unsafe { lab_api::oslab_space_destroy(a) };
            let _ = console::oslab_println!("destroy={}", r_destroy);
        }*/

        /*unsafe {
            lab_api::oslab_judge_lab_4_group_physical_pages_testcase();
        }

        unsafe {
            lab_api::oslab_judge_lab_4_case_vm_bad_pointer_testcase();
        }
    }
    */

    // 实验五：先试跑 hello，再运行不带文件名的 cat。
    // 说明：物理页池初始化已移到下方正常启动流程，在安装陷阱入口之后执行。
    /*
    let result = unsafe {
        teaching::run("hello")
            .and_then(|_| teaching::run("cat"))
    };
    if let Err(err) = result {
        let _ = console::oslab_println!("run: {}", err);
    }

    unsafe {
        lab_api::oslab_judge_lab_5_testcase();
    }
    */

    // 实验六

        /*
        let _ = lab6_brk_shrink_check();
        if let Err(rc) = unsafe { teaching::run("heap") } {
            let _ = console::oslab_println!("heap: {}", rc);
        }
        unsafe {
            lab_api::oslab_judge_lab_6_case_brk_user_buffer_testcase();
        }
        try_pause();
        */
        
        // 实验七：打开时钟抢占，然后运行整个实验七评测。
        /*
        crate::sleep::enable_preemption();
        unsafe {
            lab_api::oslab_judge_lab_7_testcase();
        }
        */

        // 完成实验七的调度与串口输入后重新判定实验四
        /*
        crate::sleep::enable_preemption();
        unsafe {
            lab_api::oslab_judge_lab_4_testcase();
        }
        */

        // 实验八
        /*
        if let Err(rc) = unsafe { teaching::run("mq-fifo") } {
            let _ = console::oslab_println!("mq-fifo: {}", rc);
        }
        
        unsafe {
            lab_api::oslab_judge_lab_8_case_mq_bad_pointer_testcase();
        }
        
        if let Err(rc) = unsafe { teaching::run("mq") } {
            let _ = console::oslab_println!("mq: {}", rc);
        }
        
        unsafe {
            lab_api::oslab_judge_lab_8_testcase();
        }
        */

        // 实验九：挂载课程镜像，查找 cat，再卸载。
        /*

        let rc = mount_course();
        let _ = console::oslab_println!("mount={}", rc);
        /*
        if rc == 0 {
            show_cat();

            // 试跑 files
            if let Err(err) = unsafe {
                teaching::run("files")
            } {
                let _ = console::oslab_println!("files: {}", err);
            }

            let rc = unsafe {
                lab_api::oslab_minifs_unmount()
            };
            let _ = console::oslab_println!("unmount={}", rc);
        }
        */

        /*
        if rc == 0 {
            // files-rw 写入并读回 notes 后退出，cat-notes 再按参数读取 notes。
            // 两个任务共用同一次挂载，中间不能卸载或换镜像。
            let result = unsafe {
                teaching::run("files-rw")
                    .and_then(|_| teaching::run("cat-notes"))
            };
            if let Err(err) = result {
                let _ = console::oslab_println!("run: {}", err);
            }

            let rc = unsafe {
                lab_api::oslab_minifs_unmount()
            };
            let _ = console::oslab_println!("unmount={}", rc);
        }
        */

        if rc == 0 {
            let result = unsafe {
                teaching::run("files-rw")
                    .and_then(|_| teaching::run("stat-notes"))
                    .and_then(|_| teaching::run("ls"))
                    .and_then(|_| teaching::run("rename-notes"))
                    .and_then(|_| teaching::run("ls"))
            };
            if let Err(err) = result {
                let _ = console::oslab_println!("run: {}", err);
            }

            let rc = unsafe {
                lab_api::oslab_minifs_unmount()
            };
            let _ = console::oslab_println!("unmount={}", rc);
        }

        /*
        unsafe {
            lab_api::oslab_judge_lab_9_testcase();
        }
        */

        */

         // 实验九
        /*unsafe {
            lab_api::oslab_judge_lab_9_testcase();
        }

        // 实验九选做
        unsafe {
            lab_api::oslab_judge_lab_9_group_extensions_testcase();
        }*/

        // 实验十：打开时钟抢占，挂载镜像，运行 files 留下 notes，再启动 shell。
        /*crate::sleep::enable_preemption();

        let mut rc = mount_course();
        if rc == 0 {
            let session = unsafe { teaching::run("files") }
                .and_then(|_| run_shell());
            let end = unsafe { lab_api::oslab_minifs_unmount() };
            rc = session.err().unwrap_or(end);
        }
        if rc != 0 {
            let _ = console::oslab_println!("session error={}", rc);
        }*/
        /*crate::sleep::enable_preemption();
        unsafe {
            lab_api::oslab_judge_lab_10_group_completion_testcase();
        }
        crate::sleep::enable_preemption();
        unsafe {
            lab_api::oslab_judge_lab_10_testcase();
        }*/

        // 实验十一
        /*
        crate::sleep::enable_preemption();
        unsafe {
            lab_api::oslab_judge_lab_11_testcase();
        }
        */

    // 正常启动：先安装陷阱入口，再初始化物理页池。
    unsafe {
        core::arch::asm!(
            "csrw stvec, {}",
            in(reg) trap_entry as *const () as usize
        );
        core::arch::asm!("csrw sscratch, zero");
    }

    let rc = unsafe { pages::map_pool() };
    if rc == 0 {
        // 进入交互 shell。
        crate::sleep::enable_preemption();

        let _ = crate::stdio::set_stdin_owner(0);
        let mut session_rc = mount_course();
        if session_rc == 0 {
            let session = run_shell();
            let end = unsafe { lab_api::oslab_minifs_unmount() };
            session_rc = session.err().unwrap_or(end);
        }
        if session_rc != 0 {
            let _ = console::oslab_println!("session error={}", session_rc);
        }

    }

    

    // oslab_judge();
    
    console::flush();
    let stop = sbi::oslab_sbi_system_reset(0, 0);
    let _ = console::write_line(format_args!("shutdown error={}", stop.error));
    runtime::oslab_unimplemented()
}
