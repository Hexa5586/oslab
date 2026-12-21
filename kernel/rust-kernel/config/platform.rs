//! QEMU virt 的物理地址、设备窗口和时钟。
//!
//! 分页后通过映射访问这些物理地址。RAM 总范围还包括固件、内核和保留区。
//! 实验四请按《内核功能规范》的内存布局表确定普通页池的边界。

/// 物理内存从 `0x80000000` 开始。
pub const RAM_BASE: u64 = 2147483648;
/// 共 256 MiB，单位为字节。
pub const RAM_SIZE: u64 = 268435456;
/// 右边界 `0x90000000`，最后一字节是 `0x8fffffff`。
pub const RAM_END: u64 = 2415919104;

/// UART0 首寄存器的物理地址为 `0x10000000`。实验一按字节访问寄存器。
pub const UART0_BASE: u64 = 268435456;
/// 串口寄存器窗口共 `0x100` 字节。
pub const UART0_SIZE: u64 = 256;
/// 用于计算波特率的输入时钟，单位为 Hz。
pub const UART0_INPUT_CLOCK_HZ: u64 = 3686400;
/// PLIC 中断源编号。实验一使用轮询，可以先放下这个编号。
pub const UART0_INTERRUPT: u32 = 10;

/// QEMU virt 实时时钟的物理地址为 `0x101000`。
pub const RTC_BASE: u64 = 1052672;
/// 实时时钟的寄存器窗口占一页。
pub const RTC_SIZE: u64 = 4096;
/// 启动时的日期和时间。
pub const RTC_BASE_TIME: &str = "2000-01-01T00:00:00";
/// 跟随虚拟机时钟。
pub const RTC_CLOCK: &str = "vm";
/// 关闭额外的漂移补偿。
pub const RTC_DRIFTFIX: &str = "none";

/// 设置时钟中断用这个频率。`time` 每秒增加 10,000,000，1 毫秒对应 10,000 个计数单位。
pub const TIMEBASE_FREQUENCY_HZ: u64 = 10000000;
