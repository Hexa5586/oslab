// SPDX-License-Identifier: MIT
//! 这里把 UART 的三个 C 接口包装成 Rust 函数。寄存器读写留给内核。

unsafe extern "C" {
    #[link_name = "oslab_uart_put"]
    fn uart_put(byte: u8);
    #[link_name = "oslab_uart_try_get"]
    fn uart_try_get() -> i32;
    #[link_name = "oslab_uart_flush"]
    fn uart_flush();
}

/// 向串口提交一个字节，线路可能还在发送。
///
/// - `byte`  取值 0 到 255。原样发送 NUL、回车和换行，不做字符编码转换。
///
/// 字节交给发送器后就返回。关机前调用 [`flush`] 等待发送完成。
pub fn put(byte: u8) {
    // 启动时已映射 UART。三个符号由内核按上面的 C 调用约定导出。
    unsafe { uart_put(byte) };
}

/// 只查一次串口，不等待用户输入。
///
/// 有输入返回 `Some(byte)`，其中 `byte` 为 0 到 255。无输入立即返回 `None`，和收到的 `Some(0)` 不同。
pub fn try_get() -> Option<u8> {
    // 先判断 -1 再缩为 u8。先转换会把没有输入和字节 255 混在一起。
    match unsafe { uart_try_get() } {
        -1 => None,
        byte => Some(byte as u8),
    }
}

/// 等串口的最后一位也发完再返回。关机前调用，不另发字节。
pub fn flush() {
    unsafe { uart_flush() };
}
