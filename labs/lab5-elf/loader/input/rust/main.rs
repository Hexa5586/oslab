#![no_std]
#![no_main]
use oslab_syscall::{oslab_rust_sys_exit as exit, oslab_rust_sys_write as write};

static MESSAGE: &[u8] = b"oslab rust user elf\n";
static mut INITIAL: u64 = 0x1234;
static mut ZEROED: [u8; 4097] = [0; 4097];

// Rust 函数的第一条指令就可能改动 sp。先在真正的程序入口检查栈和参数。
// 只要求栈首在规定的 64 KiB 内，并不固定那三个零放在栈的哪个偏移。
core::arch::global_asm!(
    r#"
    .section .text.start,"ax",@progbits
    .balign 4
    .globl _start
    .type _start,@function
_start:
    andi t0, sp, 15
    bnez t0, .Lbad_sp
    li t0, 0x3ffffe0000
    bltu sp, t0, .Lbad_sp
    li t0, 0x3fffff0000 - 24
    bltu t0, sp, .Lbad_sp

    bnez a0, .Lbad_argc
    addi t0, sp, 8
    bne a1, t0, .Lbad_argv
    ld t0, 0(sp)
    ld t1, 8(sp)
    or t0, t0, t1
    ld t1, 16(sp)
    or t0, t0, t1
    bnez t0, .Lbad_words
    li a0, 0
    j {run}

.Lbad_argc:
    li a0, 15
    j {run}
.Lbad_argv:
    li a0, 16
    j {run}
.Lbad_words:
    li a0, 17
    j {run}
.Lbad_sp:
    li a0, 14
    li a7, 93
    ecall
1:  j 1b
    .size _start, .-_start
"#,
    run = sym run,
);

// 栈可以使用时照常输出，避免把错误的 argv 误报成第一次 write 没有写出内容。
extern "C" fn run(start_status: i32) -> ! {
    unsafe {
        if core::ptr::read_volatile(&raw const INITIAL) != 0x1234 {
            exit(11)
        }
        let base = (&raw const ZEROED).cast::<u8>();
        for i in 0..4097 {
            if base.add(i).read_volatile() != 0 {
                exit(12)
            }
        }
        core::ptr::write_volatile(&raw mut INITIAL, 0x1235);
        core::ptr::write_volatile((&raw mut ZEROED).cast::<u8>(), 1);
        let written = write(1, MESSAGE.as_ptr(), MESSAGE.len() as u64);
        exit(if written == MESSAGE.len() as i64 { start_status } else { 13 })
    }
}

#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { exit(1) }
}
