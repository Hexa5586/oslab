/** @file
 * @brief Rust 的固定堆通过 bindings.rs 调用这四个函数。内核入口使用上层的 heap 模块。
 */
#ifndef OSLAB_KERNEL_HEAP_H
#define OSLAB_KERNEL_HEAP_H

#include <stdbool.h>
#include <stddef.h>

/** @brief 传 0 时采用的默认对齐，也是 C 接口允许显式指定的最小对齐字节数。 */
#define OSLAB_KERNEL_HEAP_DEFAULT_ALIGNMENT ((size_t)16)
/** @brief 对齐上限为一页，单位是字节。整块申请的长度本身可以大于一页。 */
#define OSLAB_KERNEL_HEAP_MAX_ALIGNMENT ((size_t)4096)

/**
 * @brief 启动汇编建立高半区映射后调用一次，准备内核堆。
 * @return 首次成功返回 `true`。布局无效或重复调用返回 `false`，已有分配保持原样。
 */
bool oslab_heap_initialize(void);

/**
 * @brief 从内核堆申请一块尚未初始化的连续内存。
 * @param[in] size 需要的字节数，至少为 1。空闲块还要能容纳块头和对齐填充。
 * @param[in] alignment 首地址的字节对齐。传 0 使用默认的 16，也可传 16 到 4096 之间的 2 的幂，含两端。
 * @return 成功返回首地址，可用范围为从这里起的 `size` 字节。堆未就绪、长度为 0、对齐无效、计算溢出或空间不足返回 `NULL`。
 * @note 用完把原首地址交回 `oslab_heap_free`，不要交回块内地址。
 */
void *oslab_heap_alloc(size_t size, size_t alignment);

/**
 * @brief 归还整块内核堆内存，块头记录了需要收回的范围。
 * @param[in] pointer 本堆分配且尚未释放的原首地址。传 `NULL` 无操作。
 * @pre 不传块内地址，不重复释放。调用后不再通过任何指针访问该块。
 */
void oslab_heap_free(void *pointer);

/**
 * @brief 查询堆区总字节数。
 * @return 初始化前为 0，随后返回整个堆区的长度，包含分配器的管理空间。分配和释放都不会改变它。
 */
size_t oslab_heap_usable_bytes(void);

#endif
