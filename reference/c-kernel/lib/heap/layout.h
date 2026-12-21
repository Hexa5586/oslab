/** @file
 * @brief 物理区间 [0x82012000, 0x83012000) 经启动页表映射到
 * [0xffffffc002012000, 0xffffffc003012000)，大小均为 16 MiB。
 * 分配器返回虚拟地址。初始化时还会用链接符号核对可用区间。
 */
#ifndef OSLAB_HEAP_LAYOUT_H
#define OSLAB_HEAP_LAYOUT_H
#include <stdint.h>

/** @brief 堆的内核虚拟起点。分配器通过此地址访问第一块内存。 */
#define OSLAB_HEAP_LAYOUT_VIRT_START UINT64_C(18446743798865272832)
/** @brief 堆的虚拟预留上界，不含此地址。两端相减得到预留字节数。 */
#define OSLAB_HEAP_LAYOUT_VIRT_RESERVED_END UINT64_C(18446743798882050048)
/** @brief 启动页表将堆的第一个虚拟页映射到这一物理页首。 */
#define OSLAB_HEAP_LAYOUT_PHYS_START UINT64_C(2181111808)
/** @brief 堆的物理预留上界，不含此地址。整个预留区都不能另作普通页分配。 */
#define OSLAB_HEAP_LAYOUT_PHYS_RESERVED_END UINT64_C(2197889024)
/** @brief 堆边界按 4 KiB 页对齐，以字节为单位。 */
#define OSLAB_HEAP_LAYOUT_PAGE_SIZE UINT64_C(4096)

#endif
