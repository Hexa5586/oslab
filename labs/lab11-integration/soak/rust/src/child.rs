// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]

static mut PROGRESS: u64 = 1;
const TERMINAL_MARKER: &[u8] = b"SOAK child terminal\n";

fn child(argc: usize, argv: *const *const u8) -> i32 {
    if argc != 2 || argv.is_null() { return 110; }
    let Some(bytes) = (unsafe { oslab_app::argv_bytes(argc, argv, 1) }) else { return 111; };
    if bytes.len() != 1 || !(b'0'..=b'7').contains(&bytes[0]) { return 112; }
    for index in 0..32 {
        unsafe {
            let previous = core::ptr::read_volatile(&raw const PROGRESS);
            core::ptr::write_volatile(&raw mut PROGRESS, previous.wrapping_add(index + 1));
            let _ = oslab_app::basic::oslab_rust_sys_yield();
        }
    }
    if unsafe {
        oslab_app::basic::oslab_rust_sys_write(
            1, TERMINAL_MARKER.as_ptr(), TERMINAL_MARKER.len() as u64)
    } != TERMINAL_MARKER.len() as i64 { return 113; }
    (bytes[0] - b'0') as i32
}

oslab_app::rust_app_entry!(child);

#[panic_handler]
fn panic(_information: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(113) }
}
