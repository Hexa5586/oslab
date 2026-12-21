/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_ENABLE_GRAPHICS_V1
#error "graphics wrappers require explicit graphics v1 opt-in"
#endif
#ifndef OSLAB_GRAPHICS_H
#define OSLAB_GRAPHICS_H

#include <stddef.h>
#include <stdint.h>
#include "oslab/graphics_abi.h"

#if !defined(__BYTE_ORDER__) || !defined(__ORDER_LITTLE_ENDIAN__) || \
    __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "oslab graphics v1 wire ABI requires a little-endian target"
#endif
#if !(defined(__riscv) && defined(__riscv_xlen) && __riscv_xlen == 64)
#error "oslab graphics v1 requires RV64"
#endif
#if UINTPTR_MAX != UINT64_MAX
#error "oslab graphics v1 requires 64-bit pointers"
#endif

#ifdef __cplusplus
extern "C" {
#endif


/* 上次失败时的正错误号。成功时不改这个值。 */
extern int oslab_graphics_errno;

/**
 * @brief 提交一帧紧排的 BGRA8888 图像。成功时内核已复制整帧，可以复用原数组，实际显示可能稍晚。
 * @param[in] pixels 用户像素缓冲区，逐行从左到右排列。每个像素按蓝、绿、红、透明度的次序占 4 字节。
 * @param[in] byte_len 必须等于 `width * height * 4`，不含额外填充。
 * @param[in] width 每行 1 到 1280 个像素。
 * @param[in] height 每帧 1 到 720 行。
 * @param[in] format 本版只接受 1，表示 BGRA8888。
 * @return 成功返回 0，失败返回 -1，并把正错误号写入 `oslab_graphics_errno`。成功不清除先前的错误号。
 * @pre 在调用期间，保证像素区从首地址开始的 `byte_len` 字节连续可读且内容不变。
 */
int oslab_graphics_display_submit(const uint8_t *pixels, uint64_t byte_len,
                                  uint32_t width, uint32_t height,
                                  uint32_t format);

/**
 * @brief 非阻塞地读取完整事件组。队列为空或第一组放不下时返回的记录数为 0。
 * @param[out] events 容纳 `capacity` 条记录的可写数组。每条 16 字节，按 4 字节对齐。
 * @param[in] capacity 目标容量，1 到 16，按记录条数计算。传 16 需要 256 字节。
 * @param[in] flags 保留标志，本版只接受 0。
 * @return 成功返回实际记录数，至多 `capacity` 条。失败返回 -1，将正错误号写入 `oslab_graphics_errno`。成功不清除旧错误号。
 * @pre 直到调用返回都须保留整个输出区供独占写入。只读取本次成功返回的记录。
 */
int64_t oslab_graphics_input_read(struct oslab_graphics_event *events,
                                  uint64_t capacity, uint64_t flags);

#ifdef __cplusplus
}
#endif
#endif
