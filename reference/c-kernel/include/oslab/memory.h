/** @file
 * @brief 普通页、用户地址空间和用户堆。
 *
 * 先用 oslab_page_alloc() 取到物理页，再用 oslab_space_map() 把它交给地址空间。
 * 只有撤销映射拿回这张页后，调用者才能直接归还它。
 * 这里的接口由内核实现。返回 int32_t 的操作成功时返回 0，失败返回负错误码并保留输出原值。
 */
#ifndef OSLAB_MEMORY_H
#define OSLAB_MEMORY_H

#include <stdint.h>
#include "user-entry.h"

/** @brief 允许读取。接口用第 0 位，换成 Sv39 叶项时要移到第 1 位。 */
#define OSLAB_MEM_READ  UINT64_C(1)
/** @brief 允许写入。Sv39 的可写页也要可读，单独请求写权限没有合法的叶项编码。 */
#define OSLAB_MEM_WRITE UINT64_C(2)
/** @brief 允许从映射中取指。装入程序后，入口必须落在允许执行的用户页上。 */
#define OSLAB_MEM_EXEC  UINT64_C(4)
/** @brief 允许用户态访问。它不自动授予读、写或取指权限，仍要检查相应的位。 */
#define OSLAB_MEM_USER  UINT64_C(8)

/** 对应用户虚拟地址的那一个字节在哪里，允许怎样访问？ */
struct oslab_mapping {
    uint64_t physical;    /**< 包含页内偏移的完整物理地址。 */
    uint64_t permissions; /**< R、W、X、U 的组合。 */
    uint64_t page_bytes;  /**< 叶项覆盖的字节数。普通用户页为 4096。 */
};

/**
 * @brief 从普通页池分配一张 4096 字节的页。
 * @param[out] physical 内核中可写的 64 位整数地址，非空且按 8 字节对齐。成功时写入按页对齐的物理地址。
 * @return 成功返回 0。空指针返回 `-22`，页池耗尽返回 `-12`，失败时不改输出。
 * @note 返回的整数指向物理页首。通过内核映射读写页内数据，不能把输出参数本身当成新页。
 */
int32_t oslab_page_alloc(uint64_t *physical);

/**
 * @brief 把仍归调用者的一张普通页交回页池。
 * @param[in] physical 页首物理地址，取值从 `0x86023000` 到 `0x8ffff000`，含两端，按 4096 字节对齐。
 * @return 成功返回 0。未对齐、落在保留区、已归还或已交给地址空间等情况返回 `-22`。
 * @note 已交给地址空间的页要先撤销映射，取回所有权。成功释放后不能再用旧指针访问。
 */
int32_t oslab_page_free(uint64_t physical);

/**
 * @brief 创建私有用户地址空间。内核代码、栈和设备仍须可达。
 * @param[out] space 用于接收新句柄的非空可写地址，能存放一个指针，按 8 字节对齐。
 * @return 成功返回 0。输出地址为空返回 `-22`，内存不足返回 `-12`。失败时不改输出。
 */
int32_t oslab_space_create(void **space);

/**
 * @brief 回收本空间的私有页表和数据页，保留共享的内核映射。
 * @param[in] space 调用者持有的有效句柄。先切走当前页表和栈。不能销毁借自任务的空间。
 * @return 成功返回 0，句柄失效。空指针返回 `-22`，活动空间返回 `-16`，借自任务的空间返回 `-1`。
 * @note 任务的空间由 `oslab_task_join` 在回收任务时释放。
 */
int32_t oslab_space_destroy(void *space);

/**
 * @brief 把调用者持有的一张页交给用户空间，保留页中原有内容。
 * @param[in] space 非空的有效地址空间句柄。
 * @param[in] va 目标页首虚拟地址，按 4096 字节对齐，位于 `[0x10000, 0x3fffff0000)`。
 * @param[in] pa 调用者仍持有的普通页首物理地址，按 4096 字节对齐。
 * @param[in] permissions 仅组合 R=1、W=2、X=4、U=8。必须有 U，至少有一种访问权限，有 W 就必须有 R。
 * @return 成功返回 0。已有映射或碰到 RTC、UART 保留页时返回 `-17`，非法参数返回 `-22`。失败时页仍归调用者。
 */
int32_t oslab_space_map(void *space, uint64_t va, uint64_t pa, uint64_t permissions);

/**
 * @brief 撤销用户映射，使旧翻译失效，再把物理页交还调用者。
 * @param[in] space 拥有该映射的有效非空句柄。
 * @param[in] va 要撤销的用户页首地址，按 4096 字节对齐，位于 `[0x10000, 0x3fffff0000)`。
 * @param[out] physical 非空、按 8 字节对齐的可写地址。写出页首物理地址，调用者可以再次映射或释放。
 * @return 成功返回 0。找不到对应的用户映射返回 `-2`。失败时保留原输出。
 */
int32_t oslab_space_unmap(void *space, uint64_t va, uint64_t *physical);

/**
 * @brief 查询用户虚拟地址所指的一个字节，不改变页的归属。
 * @param[in] space 要查询的有效非空句柄。
 * @param[in] va 用户虚拟地址，位于 `[0x10000, 0x3fffff0000)`。可以指向页内任意字节。
 * @param[out] mapping 非空、按 8 字节对齐的可写结果。接收含页内偏移的物理地址、课程权限位和叶项覆盖的字节数。
 * @return 成功返回 0。没有对应的用户映射返回 `-2`。失败时保留原输出。
 */
int32_t oslab_space_lookup(void *space, uint64_t va, struct oslab_mapping *mapping);

/**
 * @brief 一次为连续的虚拟页分配已清零的物理页。
 * @param[in] space 目标地址空间的有效非空句柄。
 * @param[in] va 非空区间的首地址按 4096 字节对齐，整个区间须位于 `[0x10000, 0x3fffff0000)`，不占用设备页。
 * @param[in] pages 页数，按每页 4096 字节计算。传 0 时只需句柄和权限有效，不增加映射。
 * @param[in] permissions 只用 R=1、W=2、X=4、U=8。必须有 U 和至少一种访问权限，有 W 就必须有 R。
 * @return 成功返回 0。非空区间越界或未对齐返回 `-22`。失败时撤销本次新增的映射，归还新分配的页，保留已有内容。
 */
int32_t oslab_space_map_zeroed_range(void *space, uint64_t va, uint64_t pages,
                                     uint64_t permissions);

/** @name 在用户空间和内核之间复制
 * 成功返回复制的字节数。长度为 0 时不访问数据指针。
 * 长度或地址计算溢出返回 -75，缺页、权限不足或越界返回 -14。
 * 要先检查整个范围。即使只在最后一页出错，目的区的第一个字节也不能改变。
 * @{ */

/**
 * @brief 从指定用户空间读入内核，先检查整段再开始复制。
 * @param[in] space 源空间的有效非空句柄。长度为 0 时仍要提供。
 * @param[out] destination 内核可写缓冲区，至少容纳 `length` 字节。长度为 0 时可传空指针。
 * @param[in] user_va 起始用户虚拟地址。非空区间必须全部在用户区内，每页都有 U 和 R 权限，允许跨页。
 * @param[in] length 字节数，范围从 0 到有符号 64 位整数的最大值。传 0 不访问两端数据。
 * @return 成功返回复制的字节数。长度或地址计算溢出返回 `-75`，缺页、权限不足或越界返回 `-14`。失败时整个目的区不变。
 */
int64_t oslab_space_copy_in(void *space, void *destination, uint64_t user_va, uint64_t length);

/**
 * @brief 把内核数据写入指定用户空间，先检查整段再开始复制。
 * @param[in] space 目的空间的有效非空句柄。长度为 0 时仍要提供。
 * @param[in] user_va 起始用户虚拟地址。非空区间必须全部在用户区内，每页都有 U 和 W 权限，允许跨页。
 * @param[in] source 内核可读缓冲区，至少有 `length` 字节。长度为 0 时可传空指针。
 * @param[in] length 字节数，范围从 0 到有符号 64 位整数的最大值。传 0 不访问两端数据。
 * @return 成功返回复制的字节数。长度或地址计算溢出返回 `-75`，缺页、权限不足或越界返回 `-14`。失败时整个用户目的区不变。
 */
int64_t oslab_space_copy_out(void *space, uint64_t user_va, const void *source, uint64_t length);
/** @} */

/**
 * @brief 切换当前页表根。
 * @param[in] space 要切入的有效句柄。传 `NULL` 切回启动页表。
 * @return 成功返回 0。根没有变化时保留已有的地址翻译。
 */
int32_t oslab_space_activate(void *space);

/**
 * @brief 借用指定空间运行一段用户代码，直到退出或发生同步异常，再恢复内核原有现场。
 * @param[in] space 本次调用期间一直有效的非空句柄。不能嵌套执行。
 * @param[in] entry 第一条用户指令的虚拟地址，位于 `[0x10000, 0x3fffff0000)`，按 2 字节对齐。调用者准备可执行页。
 * @param[in] sp 初始栈顶，按 16 字节对齐，范围从 `0x10000` 到 `0x3fffff0000`，含上界。实际使用的栈页要能写。
 * @param[out] out 内核独占的 16 字节结果区，非空且按 8 字节对齐。用户程序不能访问它。
 * @return 进入过用户态就返回 0。`reason` 为 1 时 `status` 是完整的正常退出值，为 2 时是故障的负错误码。
 * 进入前参数错误返回 `-22`，嵌套执行返回 `-16`，均保持输出原值。返回后用户内存中的修改仍在。
 */
int32_t oslab_space_execute(void *space, uint64_t entry, uint64_t sp,
                            struct oslab_user_result *out);

/**
 * @brief 记下用户堆的初始地址和当前堆尾，不分配堆页。
 * @param[in] space 有效非空句柄，每个空间只初始化一次。
 * @param[in] initial 按 4096 字节对齐的用户虚拟地址，范围从 `0x10000` 到 `0x3ffffdf000`，含两端。
 * @return 成功返回 0，起点非法或句柄为空返回 `-22`，重复初始化返回 `-17`。失败不改变原堆。
 */
int32_t oslab_space_brk_init(void *space, uint64_t initial);

/**
 * @brief 查询或调整一个空间的堆尾。堆不包括堆尾指向的字节。
 * @param[in] space 已初始化用户堆的非空地址空间句柄。
 * @param[in] requested 传 0 查询。否则给出目标地址，范围从初始堆尾到 `0x3ffffdf000`，含两端，按字节移动。
 * 增长不能覆盖已有的其他映射。收缩只释放整张不再需要的页。
 * @return 成功返回实际堆尾，越界、冲突或内存不足返回原值。句柄为空或堆未初始化返回 0。
 */
uint64_t oslab_space_brk(void *space, uint64_t requested);

#endif
