#![no_std]
//! Rust原生用户ABI路径，与C各自真实执行read/write并保存直接返回值。
//! 0x21020是用户自己的普通结果区，不是内核监控接口。
#[used]
static PURPOSE: [u8; 8] = *b"SV39-ABI";
#[repr(C, align(4096))]
pub struct ProbeData([u8; 8192]);
#[used]
#[unsafe(link_section = ".data.memory_probe")]
static mut DATA: ProbeData = ProbeData({
    let mut v = [0; 8192];
    v[0] = 0x41;
    v[4094] = b'A';
    v[4095] = b'B';
    v[4096] = b'C';
    v[4097] = b'D';
    v[4112] = 0x55;
    v
});
unsafe extern "C" {
    fn oslab_rust_sys_read(fd: i32, ptr: *mut u8, count: u64) -> i64;
    fn oslab_rust_sys_write(fd: i32, ptr: *const u8, count: u64) -> i64;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_memory_probe_main(_argc: u64, _argv: *const *const u8) -> i32 {
    let result = 0x21020 as *mut i64;
    unsafe {
        result.add(0).write_volatile(0x53563339);
        result
            .add(1)
            .write_volatile(oslab_rust_sys_read(0, 0x21011 as *mut u8, 1));
        result
            .add(2)
            .write_volatile((0x21011 as *const u8).read_volatile() as i64);
        result
            .add(3)
            .write_volatile(oslab_rust_sys_write(1, 0x20ffe as *const u8, 4));
        result
            .add(4)
            .write_volatile(oslab_rust_sys_write(1, 0x40ffe as *const u8, 4));
        result
            .add(5)
            .write_volatile(oslab_rust_sys_read(0, 0x20000 as *mut u8, 4));
        result
            .add(6)
            .write_volatile(oslab_rust_sys_write(1, (u64::MAX - 1) as *const u8, 4));
        result
            .add(7)
            .write_volatile(oslab_rust_sys_write(1, 0x30000 as *const u8, 1));
        result
            .add(8)
            .write_volatile((0x21010 as *const u8).read_volatile() as i64);
        result
            .add(9)
            .write_volatile(oslab_rust_sys_read(0, 0x21010 as *mut u8, 1));
        result
            .add(10)
            .write_volatile((0x21010 as *const u8).read_volatile() as i64);
        result.add(11).write_volatile(1);
    }
    0
}
