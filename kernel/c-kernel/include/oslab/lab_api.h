/** @file
 * @brief 在 src/main.c 中包含这个文件即可使用实验接口。
 *
 * 测试入口见 judge.h。内存和用户程序执行见 memory.h。
 * 任务、MiniFS 和队列见 core-services.h。选做的图形实验见 graphics.h。
 * 下列四个函数由课程提供，实验五开始可以用它们取出用户程序。
 */
#ifndef OSLAB_LAB_API_H
#define OSLAB_LAB_API_H

#include "judge.h"
#include "user-entry.h"
#include "memory.h"
#include "core-services.h"
#include "graphics.h"

#ifndef OSLAB_COURSE_RESOURCES_H
#define OSLAB_COURSE_RESOURCES_H
#include <stddef.h>
#include <stdint.h>

/**
 * @brief 查询只读输入目录的项数。目录包含教学程序，也包含为验收准备的有意损坏的文件。
 * @return 当前文件数 n。目录下标从 0 开始，只有小于 n 的下标有效。
 */
size_t oslab_course_input_count(void);

/**
 * @brief 借用目录项名称。名称从 labs 下一级开始，不随宿主机的存放位置改变。
 * @param[in] index 从 0 开始的下标，须小于 `oslab_course_input_count()`。
 * @return 指向以 NUL 结尾的只读名称，内核运行期间有效，不能改写或释放。越界返回 `NULL`。
 */
const char *oslab_course_input_name(size_t index);

/**
 * @brief 查询目录项的文件长度。
 * @param[in] index 从 0 开始的下标，须小于 `oslab_course_input_count()`。
 * @return 文件的字节数。下标越界也返回 0，判断空文件前先检查下标。
 */
size_t oslab_course_input_size(size_t index);

/**
 * @brief 按目录名复制一个完整文件。原始字节可能来自有意损坏的测试文件，加载前仍要校验。
 * @param[in] name 以 NUL 结尾的完整逻辑名，按字节精确匹配，可直接用 `oslab_course_input_name` 的非空返回值。
 * @param[out] destination 内核中的非空可写缓冲区，不能与只读输入重叠。复制时不附加 NUL。
 * @param[in] capacity 实际可写的字节数，至少为文件长度。传 0 只能容纳空文件。
 * @return 成功返回文件字节数。指针为空、找不到名称或容量不足时返回 -1，不写入任何字节。
 * @pre 名称须可读到结尾。调用者负责保证实际容量，库无法从指针推断缓冲区大小。
 */
int64_t oslab_course_input_copy(const char *name, void *destination, size_t capacity);
#endif

#endif
