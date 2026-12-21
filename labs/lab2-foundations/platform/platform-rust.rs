#![no_std]
// 直接读取Rust框架的本地给定声明，不能借用参考内核的内存管理实现。
#[path = "../../../kernel/rust-kernel/config/platform.rs"]
mod platform;
#[repr(C)]
pub struct Snapshot { values: [u64; 10], strings: [[u8; 24]; 3] }
fn text(s: &str) -> [u8; 24] {
    let mut result = [0; 24];
    for (index, value) in s.bytes().take(23).enumerate() { result[index] = value; }
    result
}
// out指向调用者提供的可写结果区；同C声明使用相同C布局与ABI。
#[no_mangle]
pub unsafe extern "C" fn oslab_platform_practice_rust_snapshot(out: *mut Snapshot) {
    out.write(Snapshot {
        values: [platform::RAM_BASE, platform::RAM_SIZE, platform::RAM_END,
                 platform::UART0_BASE, platform::UART0_SIZE, platform::UART0_INPUT_CLOCK_HZ,
                 platform::UART0_INTERRUPT as u64, platform::RTC_BASE, platform::RTC_SIZE,
                 platform::TIMEBASE_FREQUENCY_HZ],
        strings: [text(platform::RTC_BASE_TIME), text(platform::RTC_CLOCK), text(platform::RTC_DRIFTFIX)],
    });
}
