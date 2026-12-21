//! 先原样记下陷阱现场，再看哪种处理办法适用于这次陷阱。

/// 把无符号数 `value` 以十进制追加到当前行，例如打印错误号的绝对值。
/// 这里不换行，调用者还可以接着写文件名或其他字段。
pub fn decimal(value: usize) {
    // 错误处理路径只尝试输出，打印失败时不再触发第二次错误。
    let _ = crate::console::oslab_print!("{}", value);
}

/// 读取陷阱帧 `frame`，把来源、原因寄存器、出错位置和附加值按原样送到串口。
/// 在修改返回地址前调用，诊断中才能看到引起这次陷阱的指令地址。
pub fn report(frame: &crate::trap::TrapFrame) {
    // sstatus 的第 8 位 SPP 保存陷入前的特权级，与现在执行打印的特权级是两回事。
    let from = if frame.sstatus & 0x100 == 0 { "U" } else { "S" };
    let _ = crate::console::oslab_println!(
        "[{} 态陷阱] scause=0x{:016x} sepc=0x{:016x} stval=0x{:016x}",
        from,
        frame.scause,
        frame.sepc,
        frame.stval
    );
}
