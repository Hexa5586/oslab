// SPDX-License-Identifier: MIT
use core::fmt::{self, Write};
use crate::raw;

/// 输出可能停在半路。已经发到串口的字节不会撤回。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum PrintError {
    /// 被格式化对象的 `fmt` 返回了错误。
    Formatting,
    /// 已发送的字节数加上当前片段会超过 `usize` 的上限。
    LengthOverflow,
}

/// 一次格式化专用的串口写入器。`fmt::write` 可以多次调用 `write_str`，各片段共享同一份计数。
/// `fmt::Error` 本身不记录失败原因，因此另存一个标志来区分计数溢出和对象的格式化错误。
struct ByteWriter {
    /// 本次调用已经交给串口的字节数。按 UTF-8 字节计数，一个字符可能占多字节。
    count: usize,
    /// 当前片段无法计入总数时置位，供 `write_fmt` 从 `fmt::Error` 还原失败原因。
    overflow: bool,
}

impl Write for ByteWriter {
    /// 把 `text` 的 UTF-8 字节逐一交给串口，发送完整片段后更新累计长度并返回 `Ok(())`。
    /// 若长度相加溢出则置位并返回 `fmt::Error`，不发出该片段，保留此前的输出。
    fn write_str(&mut self, text: &str) -> fmt::Result {
        // 在发送这一段的第一个字节前，先检查整段能否计入总数。
        let Some(next_count) = self.count.checked_add(text.len()) else {
            self.overflow = true;
            return Err(fmt::Error);
        };
        for byte in text.bytes() {
            raw::put(byte);
        }
        self.count = next_count;
        Ok(())
    }
}

/// 把格式化后的 UTF-8 字节依次发送到串口，不追加换行。
///
/// - `arguments`  用 `format_args!` 构造的参数。允许空正文，引用的值须在本次调用期间有效。
///
/// 成功返回 `Ok(字节数)`，一个汉字通常占多个字节。格式化失败或计数溢出返回 [`PrintError`]，已发出的字节不会撤回。
pub fn write_fmt(arguments: fmt::Arguments<'_>) -> Result<usize, PrintError> {
    let mut writer = ByteWriter {
        count: 0,
        overflow: false,
    };
    // 格式化框架只报告成功或失败。借助写入器记录的标志还原错误类型。
    match fmt::write(&mut writer, arguments) {
        Ok(()) => Ok(writer.count),
        Err(_) if writer.overflow => Err(PrintError::LengthOverflow),
        Err(_) => Err(PrintError::Formatting),
    }
}

/// 发送格式化的正文，成功后再发一个换行字节 LF。
///
/// - `arguments`  用 `format_args!` 构造的参数。空正文也会发送一个 LF。
///
/// 成功返回 `Ok(含 LF 的字节数)`。格式化失败或计数溢出时返回 [`PrintError`]，保留已发出的内容，不追加 LF。
pub fn write_line(arguments: fmt::Arguments<'_>) -> Result<usize, PrintError> {
    // 正文失败就立即返回。即使正文成功，也要给末尾的 LF 单独检查一次计数上限。
    let count = write_fmt(arguments)?;
    let Some(total) = count.checked_add(1) else {
        return Err(PrintError::LengthOverflow);
    };
    raw::put(b'\n');
    Ok(total)
}
