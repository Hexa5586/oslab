/** @file
 * @brief 按地址逐个检查 Virtio 窗口。
 */
#ifndef REFERENCE_DEVICES_H
#define REFERENCE_DEVICES_H
#include "kernel.h"

/** @brief 第一次传入值为 0 的游标。找到一个设备后保留游标，就可以接着找下一个。
 * @param id DeviceID 寄存器的值。GPU 为 16，键盘和指针设备（tablet）都是 18。
 * @param cursor 下次查找从哪个窗口开始，指向可写的下标。
 * @return 匹配的寄存器窗口首地址。没有更多设备时返回 NULL。
 */
volatile uint32_t *device_find(uint32_t id, size_t *cursor);
#endif
