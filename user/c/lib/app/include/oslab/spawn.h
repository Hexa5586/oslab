/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_SPAWN_H
#define OSLAB_SPAWN_H

#include <stdint.h>
#include "oslab_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 从 MiniFS 启动前台任务，内核把程序名放到新任务的第 0 个参数。
 * @param[in] program_name 遵守 MiniFS 命名规则的程序名，区分大小写。
 * @param[in] name_length 程序名的字节数，1 到 48，不含 NUL。
 * @param[in] arguments 只传额外的 `argc - 1` 项，每项占 16 字节，按 8 字节对齐，保留字段填 0。仅有程序名时必须传空指针。
 * 每项为 0 到 255 字节的 UTF-8，不含 NUL。空串不读内容指针。
 * @param[in] argc 总项数，1 到 32，包含程序名。所有字符串算上各自的末尾 NUL 总计不超过 4096 字节。
 * @param[in] completion_queue_id 调用者创建、尚未预约的空队列的完整编号，用来接收退出通知。
 * @pre 调用者拥有标准输入，且没有未解除的前台关联。
 * @return 成功返回子任务的正编号，输入转交给它。失败返回负错误码，不转交输入也不占用队列。
 * @pre 调用期间保持名称、描述符和正文可读且不变。返回后可复用它们。
 */
int64_t oslab_sys_spawn(const char *program_name, uint64_t name_length,
                        const struct oslab_spawn_arg *arguments,
                        uint64_t argc, uint64_t completion_queue_id);

#ifdef __cplusplus
}
#endif

#endif
