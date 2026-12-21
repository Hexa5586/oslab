/** @file
 * @brief 用高半区的管理地址读写物理页，用各空间的页表解释用户地址。
 */
#ifndef REFERENCE_MEMORY_H
#define REFERENCE_MEMORY_H
#include "kernel.h"

/** @brief 普通页仍归接口调用者所有。映射成功后改记为相应空间的编号。 */
#define PAGE_CALLER 1u
/** @brief 专供页表使用的页。读写表项之前核对此编号，防止把用户数据当成下级表。 */
#define PAGE_TABLE 2u
/** @brief 留给设备直接访问内存（DMA）的页，直至驱动归还整段缓冲区。 */
#define PAGE_DMA UINT32_MAX

/** @brief 保存在内核堆上的地址空间描述对象。根页标识这棵树以及归它管理的数据页。 */
typedef struct space {
    uint64_t root;  /**< 根页表的物理页首地址。每个空间独占一张。 */
    bool task_owned;  /**< 装入程序时创建的空间只能由任务回收。 */
    bool heap_ready;  /**< 为 true 后才可使用堆尾记录，防止重复初始化抹掉旧状态。 */
    uint64_t heap_min,  /**< 初始堆尾的虚拟地址，按页对齐，收缩时不能越过。 */
        heap_break;     /**< 当前堆尾的字节地址，指向用户堆之后的第一个字节。 */
} Space;  /**< 内核通过此类型访问句柄背后的地址空间。 */

/**
 * @brief 由私有根页号计算这个空间在归属表中使用的唯一编号。
 * @param space 根页已分配且尚未归还的空间。
 * @return 根页号加 3。0 留给空闲页，1 和 2 留给普通调用者和页表。根页最后归还，编号在此之前一直有效。
 */
static inline uint32_t user_owner(const Space *space) {
    /* 根页在空间存活期间不会换给别人。把页号与前面保留的三种角色编号隔开。 */
    return 3u + (uint32_t)(space->root / PAGE_BYTES);
}

/* physical_pages.c 只管理物理页，不碰用户虚拟地址。 */

/**
 * @brief 把池内物理页换成内核高半区的常驻映射。
 * @param pa 页首物理地址。
 * @return 地址越界或不对齐返回 NULL。非空时还需核对归属，归还页后不可沿用指针。
 */
void *kernel_ptr(uintptr_t pa);

/**
 * @brief 检查指定的一页是否已经交给某个使用者。
 * @param pa 页首物理地址。
 * @param owner 要比对的非零编号。
 * @return 地址有效且登记的编号与 owner 一致时返回 true。
 */
bool physical_owned(uint64_t pa, uint32_t owner);

/**
 * @brief 取一张清零的 4 KiB 页。
 * @param owner 为这张页登记的非零归属编号。
 * @param out 成功时接收物理页首。
 * @return 成功返回 0。无空闲页返回 -12，编号或输出参数无效返回 -22。
 */
int physical_alloc(uint32_t owner, uint64_t *out);

/**
 * @brief 归还一张已停止使用的页。
 * @param pa 页首物理地址。
 * @param owner 调用者持有的非零编号。
 * @return 成功返回 0。地址或归属不对返回 -22 并保留原记录。
 */
int physical_free(uint64_t pa, uint32_t owner);

/**
 * @brief 移交一张页，保留原有数据和物理地址。
 * @param pa 页首物理地址。
 * @param before 当前持有者的非零编号。
 * @param after 新持有者的非零编号。
 * @return 成功返回 0。地址无效或编号不合要求返回 -22，归属不变。
 */
int physical_transfer(uint64_t pa, uint32_t before, uint32_t after);

/**
 * @brief 分配一段已清零的连续物理页。
 * @param owner 所有新页共用的非零编号。
 * @param count 页数，不能为 0 或超过池的总页数。
 * @param alignment 首地址对齐要求，按字节计，至少 4096。
 * @param out 仅在成功时接收段首物理地址。
 * @return 成功返回 0。参数错误返回 -22，找不到合适的连续区间返回 -12。
 */
int physical_alloc_run(uint32_t owner, size_t count, size_t alignment, uint64_t *out);

/**
 * @brief 核对整段连续物理页后一起归还。
 * @param pa 第一张页的物理地址。
 * @param count 不跨过池尾的正页数。
 * @param owner 每页都须匹配的非零归属编号。
 * @return 成功返回 0。范围或归属不符返回 -22，整段仍保留。
 */
int physical_free_run(uint64_t pa, size_t count, uint32_t owner);

/* memory.c 负责页表的建立、查询和回收。 */

/**
 * @brief 建立带有内核和设备映射的新空间。
 * @param task_owned 为 true 时外部句柄只能借用，不能通过公开接口销毁。
 * @param out 成功时接收新对象，之后用 space_destroy 回收。
 * @return 成功返回 0。失败返回负错误码，保留原输出。
 */
int space_new(bool task_owned, Space **out);

/**
 * @brief 释放私有数据页、页表和描述对象，保留共享映射。
 * @param space 调用者有权回收且已经切走的空间，成功后指针失效。
 * @return 成功返回 0。空指针返回 -22，活动根返回 -16，内部错误向上传递。
 */
int space_destroy(Space *space);

/**
 * @brief 给新页设置初值后再映射，允许直接装入只读页。
 * @param space 接收新页的空间。
 * @param va 目标用户虚拟页首。
 * @param flags 含 U 的接口权限。
 * @param source 提供初值的内核缓冲区，长度为零时可传 NULL。
 * @param length 页首要填的字节数，至多 4096，其后保持全零。
 * @return 成功返回 0。参数、分配或映射失败返回负错误码并归还本次申请的页。
 */
int space_new_page(Space *space, uint64_t va, uint64_t flags, const void *source, size_t length);

/**
 * @brief 查询一处地址是否有映射，调用者另行检查用户权限。
 * @param space 提供页表的目标空间。
 * @param va 用户区任意字节的虚拟地址。
 * @param out 成功时接收含偏移的物理地址、权限和页大小。
 * @return 成功返回 0。缺项返回 -2，参数非法返回 -22，页表异常返回 -5。
 */
int space_lookup(Space *space, uint64_t va, struct oslab_mapping *out);

/**
 * @brief 切换本 hart 的根，根发生变化时同步地址翻译。
 * @param next 完整的 satp 值，切换后内核代码、栈和数据须仍可达。
 */
void space_activate_satp(uint64_t next);

/* user_copy.c 按用户权限检查整段，再动第一个字节。这三个内部函数成功都返回 0。 */

/**
 * @brief 在复制前逐页检查用户区间，避免中途出错只改了开头。
 * @param space 提供映射及数据页归属的空间。
 * @param va 用户区间的首字节虚拟地址。
 * @param length 待查字节数，为零时直接成功。
 * @param to_user 为 true 检查用户写权限，为 false 检查用户读权限。
 * @return 成功返回 0。区间回绕返回 -75，地址、权限或页归属无效返回 -14。
 */
int user_validate(Space *space, uint64_t va, uint64_t length, bool to_user);

/**
 * @brief 从用户空间读入内核，先检查整段的 U、R 及归属。
 * @param space 源地址空间。
 * @param dst 可写 length 字节且不与源重叠的内核缓冲区。
 * @param va 用户源地址，允许跨页。
 * @param length 字节数，传 0 不读写。
 * @return 成功返回 0。验证失败返回负错误码，保留整个目的区。
 */
int user_copy_in(Space *space, void *dst, uint64_t va, size_t length);

/**
 * @brief 向用户空间写出数据，先检查整段的 U、W 及归属。
 * @param space 目的地址空间。
 * @param va 用户目的地址，允许跨页。
 * @param src 可读 length 字节且不与目的区重叠的内核缓冲区。
 * @param length 字节数，传 0 不读写。
 * @return 成功返回 0。验证失败返回负错误码，保留整个目的区。
 */
int user_copy_out(Space *space, uint64_t va, const void *src, size_t length);
#endif
