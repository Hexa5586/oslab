// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]

fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    unsafe { oslab_rm::run(argc, argv) }
}

oslab_app::rust_app_entry!(app_main);

#[panic_handler]
fn panic(_information: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}
