/** @file
 * @brief QEMU virt 的物理地址、设备窗口和时钟。
 *
 * 分页后通过映射访问这些物理地址。RAM 总范围还包括固件、内核和保留区。
 * 实验四请按《内核功能规范》的内存布局表确定普通页池的边界。
 */
#ifndef OSLAB_PLATFORM_H
#define OSLAB_PLATFORM_H

#define OSLAB_RAM_BASE 2147483648  /**< 物理内存从 0x80000000 开始。 */
#define OSLAB_RAM_SIZE 268435456   /**< 共 256 MiB，单位为字节。 */
#define OSLAB_RAM_END 2415919104   /**< 右边界 0x90000000，最后一字节是 0x8fffffff。 */

/** @name UART0
 * 16550 兼容串口。实验一按字节访问寄存器，轮询收发状态。
 * @{ */
#define OSLAB_UART0_BASE 268435456         /**< 首寄存器的物理地址为 0x10000000。 */
#define OSLAB_UART0_SIZE 256               /**< 寄存器窗口共 0x100 字节。 */
#define OSLAB_UART0_INPUT_CLOCK_HZ 3686400 /**< 用于计算波特率的输入时钟，单位为 Hz。 */
#define OSLAB_UART0_INTERRUPT 10           /**< PLIC 中断源编号。 */
/** @} */

/** @name 实时时钟
 * 这里的 RTC 是 QEMU virt 的设备。设置时钟中断用下方的 time 计数频率。
 * @{ */
#define OSLAB_RTC_BASE 1052672                       /**< 物理地址 0x101000。 */
#define OSLAB_RTC_SIZE 4096                          /**< 寄存器窗口占一页。 */
#define OSLAB_RTC_BASE_TIME "2000-01-01T00:00:00"    /**< 启动时的日期和时间。 */
#define OSLAB_RTC_CLOCK "vm"                         /**< 跟随虚拟机时钟。 */
#define OSLAB_RTC_DRIFTFIX "none"                    /**< 关闭额外的漂移补偿。 */
/** @} */

/** time 每秒增加 10,000,000。等待 1 毫秒对应 10,000 个计数单位。 */
#define OSLAB_TIMEBASE_FREQUENCY_HZ 10000000

#endif /* OSLAB_PLATFORM_H */
