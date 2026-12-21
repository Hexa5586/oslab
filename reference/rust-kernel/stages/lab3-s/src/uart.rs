//! UART 的偏移量按字节计。偏移 0 读写共用，读一次就取走一个字节。

use core::arch::asm;

/// 发送保持寄存器。对偏移 0 写一个字节，设备会把它排到发送端。
const UART_THR: usize = 0;
/// 接收缓冲寄存器。对同一偏移 0 的读操作会取走队首的一个字节。
const UART_RBR: usize = 0;
/// 线路状态寄存器相对串口基址的字节偏移。多次查询不会取走数据。
const UART_LSR: usize = 5;

/// 状态第 0 位。为 1 表示至少有一个可读字节，收到的值可以是 0。
const UART_LSR_DR: u8 = 1 << 0;
/// 状态第 5 位。发送保持寄存器已空，可以写下一个字节，线路仍可能忙。
const UART_LSR_THRE: u8 = 1 << 5;
/// 状态第 6 位。保持寄存器和移位寄存器都已空，关机前要等到这一位。
const UART_LSR_TEMT: u8 = 1 << 6;

/// 把寄存器的字节偏移 `offset` 加到已映射的串口基址上，返回设备指针。
/// 本模块只用偏移 0 和 5，实际读写时必须让处理器访问设备。
fn register(offset: usize) -> *mut u8 {
    // 这里按字节偏移。若先转成多字节指针再相加，访问的寄存器就会错位。
    (super::platform::UART0_BASE as usize + offset) as *mut u8
}

/// 等待发送端可以接收下一个字节，再原样写入 `byte`。
/// 返回时这个字节可能还在移出，关机前另用 `flush` 确认。
pub(super) fn put(byte: u8) {
    unsafe {
        // 设备随时会改变状态。每轮都重新读，不能把第一次的结果留在寄存器里反复判断。
        while core::ptr::read_volatile(register(UART_LSR)) & UART_LSR_THRE == 0 {
            asm!("nop", options(nomem, nostack, preserves_flags));
        }
        core::ptr::write_volatile(register(UART_THR), byte);
    }
}

/// 按顺序发送 `bytes` 中的所有字节。遇到零不截断，换行不额外补回车，空切片不访问设备。
pub(super) fn write(bytes: &[u8]) {
    // 模式中的 & 取出一个字节值，put 接收这个值而非它的地址。
    for &byte in bytes {
        put(byte);
    }
}

/// 等待最后一个字节全部移出，然后排好设备访问和后续操作的先后次序。
pub(super) fn flush() {
    unsafe {
        while core::ptr::read_volatile(register(UART_LSR)) & UART_LSR_TEMT == 0 {
            asm!("nop", options(nomem, nostack, preserves_flags));
        }
        // 前面的串口访问必须先完成，才能让后面的关机请求生效。
        asm!("fence iorw, iorw", options(nostack, preserves_flags));
    }
}

/// 立即试读一次。没有输入返回 `None`，有输入返回 `Some(字节)` 并消费它。
/// 例如接收了一个零字节，返回的仍是 `Some(0)`。
pub(super) fn try_get() -> Option<u8> {
    unsafe {
        // 读线路状态不会取走接收字节。确认有数据以后，才在下方读一次 RBR。
        let status = core::ptr::read_volatile(register(UART_LSR));
        if status & UART_LSR_DR == 0 {
            None
        } else {
            Some(core::ptr::read_volatile(register(UART_RBR)))
        }
    }
}
