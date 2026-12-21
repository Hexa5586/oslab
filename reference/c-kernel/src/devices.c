/** @file
 * @brief 先映射八个 Virtio 窗口，按寄存器报告的设备编号逐个查找。
 */
#include "devices.h"
#include "memory.h"

/** @brief 设备区的内核虚拟起点。用这个地址读寄存器，页表负责把读写送到物理窗口。 */
#define DEVICE_VA UINT64_C(0xffffffc080000000)
/** @brief QEMU 在总线上给出 8 个相邻的 4 KiB 窗口。空窗口也占一页，扫描时靠设备号区分。 */
#define DEVICE_COUNT 8u
/** @brief 取 DEVICE_VA 的第 38 至 30 位，得到 Sv39 根下标 258。其余两级的起始下标都是 0。 */
#define ROOT_SLOT ((DEVICE_VA >> 30) & 0x1ffu)

/** @brief 链接脚本标出的启动根页表首项。这里修改的根项会随内核映射一起复制到新的用户页表。 */
extern uint64_t __boot_page_tables_start[];
/** @brief 中间级页表。第 0 项指向 device_l0，其他项保持无效，避免顺便映射无关地址。 */
static uint64_t device_l1[512] __attribute__((aligned(4096)));
/** @brief 叶表前八项各映射一个窗口。两张表都静态分配并按页对齐，不占用普通页池。 */
static uint64_t device_l0[512] __attribute__((aligned(4096)));
/** @brief 根项写入且旧地址翻译失效后才置真。扫描前检查此标记，避免访问尚未映射的设备。 */
static bool ready;

/** @brief 将页表的内核地址编码为 Sv39 非叶项。
 * @param table 按 4096 字节对齐、位于内核高地址映射内的下一级表。
 * @return 物理页号从第 10 位开始，只置有效位 V。读写执行位均为零，硬件会继续向下查表。
 */
static uint64_t table_pointer(const void *table) {
    /* 减去高地址偏移才得到物理地址。右移 12 位去掉页内偏移，再把页号放进表项。 */
    return ((((uint64_t)table - KERNEL_OFFSET) >> 12) << 10) | 1;
}

/** @brief 在启动根中接入八个设备窗口。单核启动时调用，随后创建的地址空间共享这两张表。
 * @return 成功或已经建好返回 0。根项被其他映射占用返回 -5，保留原项。
 */
int devices_init(void) {
    if (ready)
        return 0;
    /* 即使只用八个窗口，写根项也会替换整个 1 GiB 子树，先确认没有原来的使用者。 */
    if (__boot_page_tables_start[ROOT_SLOT] != 0)
        return -5;
    for (size_t i = 0; i < DEVICE_COUNT; i++) {
        uint64_t pa = UINT64_C(0x10001000) + i * 4096;
        /* 只置 V、R、W、A、D，不允许用户访问和取指。 */
        device_l0[i] = ((pa >> 12) << 10) | UINT64_C(0xc7);
    }
    /* 从下往上连接，最后才让处理器能从根走到填好的叶项。 */
    device_l1[0] = table_pointer(device_l0);
    __boot_page_tables_start[ROOT_SLOT] = table_pointer(device_l1);
    tlb_all();
    ready = true;
    return 0;
}

/** @brief 按窗口地址从低到高找下一个现代 Virtio 设备。
 * @param id 设备号。16 是显卡，18 还需检查键位才能区分键盘与指针设备。
 * @param[in,out] cursor 下次扫描的下标。首次指向 0，命中后指向下一个窗口，8 表示扫描完毕。
 * @return 匹配的寄存器组首地址。尚未建立映射、游标为空或没有匹配项时返回 NULL。
 */
volatile uint32_t *device_find(uint32_t id, size_t *cursor) {
    if (!ready || cursor == NULL)
        return NULL;
    while (*cursor < DEVICE_COUNT) {
        /* 后缀自增先用当前下标算地址，再推进游标。即使命中就返回，也不会重复选到同一设备。 */
        volatile uint32_t *r = (volatile uint32_t *)(DEVICE_VA + (*cursor)++ * 4096);
        /* 前三个 32 位寄存器依次是 MagicValue、Version 和 DeviceID。 */
        if (r[0] == UINT32_C(0x74726976) && r[1] == 2 && r[2] == id)
            return r;
    }
    return NULL;
}
