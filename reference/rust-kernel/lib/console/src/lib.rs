// SPDX-License-Identifier: MIT
#![no_std]

//! 实验一实现 `oslab_uart_put`、`oslab_uart_try_get` 和 `oslab_uart_flush` 后，
//! 就可以用 [`oslab_println!`] 输出一行，用 [`LineReader`] 收集输入。
//! 两者都只借用现有的内存，发送换行时也不会自动加上回车。

mod format;
mod line;
mod raw;

pub use format::{PrintError, write_fmt, write_line};
pub use line::{LineInitError, LineReader, LineResult};
pub use raw::{flush, put, try_get};

/// 用 `format_args!` 格式化并原样发送，不追加换行。
/// 第一个实参是格式串，后面的值与占位符匹配。允许空字符串，如 `oslab_print!("")`。
///
/// 返回 [`write_fmt`] 的结果。成功时给出发送的字节数，失败时保留已发出的内容。
#[macro_export]
macro_rules! oslab_print {
    ($($argument:tt)*) => {
        // 由编译器核对格式串和实参，直接借用这些值，省去拼接整段字符串的缓冲区。
        $crate::write_fmt(core::format_args!($($argument)*))
    };
}

/// 格式化成功后再发一个 LF。不传实参时只发这一个字节。
/// 有实参时，第一个是格式串，其余与占位符匹配。例如 `oslab_println!("n={}", n)`。
///
/// 返回 [`write_line`] 的结果。成功时的字节数包括 LF，失败时保留已发出的内容。
#[macro_export]
macro_rules! oslab_println {
    () => {
        // 空正文沿用同一条输出路径，返回计数包含单独的 LF。
        $crate::write_line(core::format_args!(""))
    };
    ($($argument:tt)*) => {
        // 先把格式说明交给 write_line。正文写出失败时，调用者会直接收到错误。
        $crate::write_line(core::format_args!($($argument)*))
    };
}
