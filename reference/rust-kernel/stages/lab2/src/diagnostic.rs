//! 报告关机失败的错误码或 panic 时的行号。

/// 把无符号数 `value` 以十进制追加到当前行，例如打印错误号的绝对值。
/// 这里不换行，调用者还可以接着写文件名或其他字段。
pub fn decimal(value: usize) {
    // 错误处理路径只尝试输出，打印失败时不再触发第二次错误。
    let _ = crate::console::oslab_print!("{}", value);
}
