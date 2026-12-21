#![no_std]
#![no_main]
#[path = "../../../../common/result.rs"]
mod result;
use result::fact;
fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    result::begin();
    fact(argc as i64);
    fact(
        (argc == 1
            && unsafe {
                oslab_app::argv_bytes(argc, argv, 0).is_some() && (*argv.add(1)).is_null()
            }) as i64,
    );
    let mut byte = 0;
    fact(unsafe { oslab_app::basic::oslab_rust_sys_read(3, &mut byte, 1) });
    fact(unsafe { oslab_app::basic::oslab_rust_sys_read(0, &mut byte, 1) });
    fact(byte as i64);
    fact(unsafe { oslab_app::basic::oslab_rust_sys_write(1, &byte, 1) });
    result::complete();
    0
}
oslab_app::rust_app_entry!(app_main);
#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}
