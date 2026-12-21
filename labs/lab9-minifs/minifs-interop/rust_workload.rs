// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]

use oslab_app::{abi, file_create, file_delete, file_read, file_write};
#[path="../../support/kernel-test/guest-case.rs"] mod guest_case;

fn run(_argc: usize, _argv: *const *const u8) -> i32 {
    let name = b"rust-check";
    let mut bytes = [0_u8; 4];
    if file_create(name) != 0 {
        return 1;
    }
    if file_write(name, b"RUST") != 0 {
        return 2;
    }
    if file_read(name, &mut bytes) != 4 || bytes != *b"RUST" {
        return 3;
    }
    if file_write(name, b"") != 0 || file_read(name, &mut bytes) != 0 {
        return 4;
    }
    if file_delete(name) != 0 || file_read(name, &mut bytes) != -abi::ENOENT {
        return 5;
    }
    0
}

fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    guest_case::start("Rust-wrapper-roundtrip", "");
    let status = run(argc, argv);
    guest_case::end("Rust-wrapper-roundtrip", "", status);
    status
}
oslab_app::rust_app_entry!(app_main);

#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}
