/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MQ_H
#define OSLAB_MQ_H

#include "oslab_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 为当前任务创建空队列，选取编号最小的可用槽。
 * @return 成功返回正的 64 位队列号，低 32 位是 0 到 15 的槽号，高位含从 1 开始的代次。没有可用槽时返回 `-28`。
 * @note 先确认返回值为正，再保存完整编号。队列最多容纳 16 条记录。
 */
int64_t oslab_sys_mq_create(void);
/**
 * @brief 发送一条普通消息，队列已满时立即返回，不等待接收者。
 * @param[in] queue_id 目标队列的完整正编号，必须保留代次。持有有效编号即可发送。
 * @param[in] message 指向一整条 72 字节请求。`requested_kind` 为 0，正文为 0 到 64 字节，未用字节全部填零。
 * @return 成功返回 0，原数组可以复用。内容非法返回 `-22`，队满返回 `-11`，队列已预约完成通知返回 `-16`。
 * 编号编码非法返回 `-22`，编号已失效返回 `-43`。
 */
int64_t oslab_sys_mq_send(uint64_t queue_id,
                          const struct oslab_mq_message *message);
/**
 * @brief 等待并取出队首的一条完整记录，调用者不必是创建者。
 * @param[in] queue_id 有效的完整队列号，不能只传槽号。
 * @param[out] record 可写的 96 字节记录，按 8 字节对齐。普通消息的种类为 1，完成记录的种类为 2。
 * @return 成功返回 0 并移除队首。队列为空就等待，等待期间被删除返回 `-43`。写出失败不取走记录。
 */
int64_t oslab_sys_mq_recv(uint64_t queue_id, struct oslab_mq_record *record);
/**
 * @brief 删除自己的队列，丢弃未领记录并唤醒等待者。
 * @param[in] queue_id 由当前任务创建的完整队列号，须包含原代次。
 * @return 成功返回 0，旧编号失效。不是所有者返回 `-1`，编码非法返回 `-22`，编号已失效返回 `-43`。
 * @note 有未领通知时一并取消。仍在运行的子任务不会被终止。
 */
int64_t oslab_sys_mq_destroy(uint64_t queue_id);

/**
 * @brief 只检查手中记录的种类，不再取队列。
 * @param[in] record 指向一条已读出的完整记录，也允许传 `NULL`。
 * @return 完成记录返回 1。空指针或其他种类返回 0。调用者还须核对来源、结束原因和状态。
 */
static inline int oslab_mq_is_completion(const struct oslab_mq_record *record) {
  return record != 0 &&
         record->kind == OSLAB_MQ_RECORD_KIND_TASK_COMPLETION;
}

#ifdef __cplusplus
}
#endif

#endif
