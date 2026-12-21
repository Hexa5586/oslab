/** @file
 * @brief 创建任务、调度、使用 MiniFS 和消息队列。
 *
 * 这些函数由内核实现。传入的缓冲区和输出指针都在内核里。
 * 例如装入一个没有参数的程序时，先用 oslab_task_create() 取得任务号，
 * 再调用 oslab_task_run()，最后用 oslab_task_join() 回收任务并读取结果。
 */
#ifndef OSLAB_CORE_SERVICES_H
#define OSLAB_CORE_SERVICES_H

#include <stdint.h>
#include <oslab/abi.h>

/** @name 创建和回收任务
 * 两个创建函数都在返回前用完 ELF 和参数。成功返回 0，写出正任务号。
 * 任务槽可以复用，同一次开机内已经用过的任务号不能再分配。
 * 创建失败返回负错误码，归还已分配的资源，有效的任务号输出写成 0。
 * @{ */

/**
 * @brief 创建无参数的用户任务，按 `argc = 0` 布置初始栈。
 * @param[in] elf 内核中非空、连续可读的静态 RV64 ELF。只在调用期间借用，返回后可释放。
 * @param[in] elf_bytes 文件实际字节数，不超过有符号 64 位整数的最大值。少于 64 字节连 ELF 文件头也放不下。
 * @param[out] out_task 非空、按 8 字节对齐的可写地址，接收本次开机尚未用过的 64 位正任务号。
 * @return 成功返回 0。参数无效返回 `-22`，ELF 格式不符或碰到 RTC、UART 保留页返回 `-8`。
 * 创建失败返回负错误码，释放本次新分配的资源，有效的任务号输出清零。
 */
int32_t oslab_task_create(const uint8_t *elf, uint64_t elf_bytes, uint64_t *out_task);

/** 创建带参数的任务时，调用者提供的一段 UTF-8 字节。 */
struct oslab_argument {
    const uint8_t *bytes; /**< 内容不含 NUL。长度为 0 时不读这里。 */
    uint64_t length;      /**< 不含末尾的 NUL，复制到用户栈时由内核补上。 */
};

/**
 * @brief 创建带参数的用户任务。返回前复制完文件和参数，不再借用原缓冲区。
 * @param[in] elf 内核中非空、连续可读的静态 RV64 ELF。
 * @param[in] elf_bytes 文件实际字节数，不超过有符号 64 位整数的最大值。至少 64 字节才能读取文件头。
 * @param[in] argc 参数项数，1 到 32，包含调用者提供的 `argv[0]`。无参数时用 `oslab_task_create`。
 * @param[in] argv 连续可读的 `argc` 个参数描述符。每项为 0 到 255 字节的 UTF-8，不含 NUL，空项不读内容指针。
 * 内核为每项补一个 NUL，补齐后所有字符串合计最多 4096 字节。
 * @param[out] out_task 非空、按 8 字节对齐的可写地址，接收 64 位正任务号。
 * @return 成功返回 0。参数非法返回 `-22`。失败返回负错误码，释放本次新分配的资源，有效的任务号输出清零。
 */
int32_t oslab_task_create_args(const uint8_t *elf, uint64_t elf_bytes, uint64_t argc,
                               const struct oslab_argument *argv, uint64_t *out_task);

/**
 * @brief 在调度回合之间借用任务的地址空间，不能自行销毁。
 * @param[in] task 已创建、尚未回收的正任务号。任务运行期间不能改动它的代码、栈或数据。
 * @param[out] out_space 非空、按 8 字节对齐的可写地址，接收一个借用的指针。任务回收时失效，调度回来后重新查询。
 * @return 成功返回 0。任务不存在或已回收返回 `-2`，输出为空返回 `-22`。失败时保留原值。
 */
int32_t oslab_task_address_space(uint64_t task, void **out_space);

/**
 * @brief 从就绪队列取一个任务执行一轮。任务让出、等待、被抢占或结束时回到调用处。
 * @return 成功返回 0，调度状态冲突返回 `-16`。返回时任务可能仍然存活。
 */
int32_t oslab_task_run_once(void);

/**
 * @brief 调度到所有任务终止。就绪队列暂时为空时，仍要处理睡眠和输入等待。
 * @return 成功返回 0，调度状态冲突返回 `-16`。直接由内核创建的任务随后还要分别调用 `oslab_task_join` 回收。
 */
int32_t oslab_task_run(void);

/**
 * @brief 等待指定任务结束并回收它。期间可以运行其他任务，不必等它们全部结束。
 * @param[in] task_id 仍存在的正任务号。同一任务只能成功回收一次。
 * @param[out] out_status 非空可写的 32 位整数地址。正常退出时接收退出值低 8 位，范围 0 到 255。
 * @param[out] out_reason 另一个非空可写的 32 位整数地址。1 表示退出，2 表示用户异常。先看原因，再解释状态。
 * @return 成功返回 0，任务号和借用的地址空间均失效。任务不存在或已回收返回 `-2`，缺少任一输出指针返回 `-22`。
 * 失败时两个输出保持原值。
 */
int32_t oslab_task_join(uint64_t task_id, int32_t *out_status, uint32_t *out_reason);

/**
 * @brief 指定标准输入的持有者。这一步本身不读写串口。
 * @param[in] task 已创建且尚未结束的正任务号，或传 0 撤销归属。
 * @return 成功返回 0。指定的任务不存在或已结束时返回 `-2`，原归属不变。
 */
int32_t oslab_task_set_stdin_owner(uint64_t task);
/** @} */

/** @name 挂载和查找文件
 * @{ */

/**
 * @brief 校验完整 MiniFS 镜像，所有文件项和数据槽通过检查后再替换当前根。
 * @param[in,out] image 一段非空、连续可读写的内核内存。起始地址不要求按结构体对齐。挂载本身不写镜像，后续文件操作可能改写。
 * @param[in] image_bytes 镜像实际字节数，须与镜像头的 `image_size` 一致。至少要有 64 字节才能读头，不能把剩余数组容量算进去。
 * @return 成功返回 0。参数或镜像格式非法返回 `-22`，仍可使用原来的根。
 * @pre 直到卸载或成功换根前，保证这段内存一直有效，不在文件系统之外改写它。
 */
int32_t oslab_minifs_mount(void *image, uint64_t image_bytes);

/**
 * @brief 解除对当前镜像的借用，不释放调用者的内存。
 * @return 成功返回 0。卸载后，先前查到的文件内容指针都不能再使用。
 */
int32_t oslab_minifs_unmount(void);

/**
 * @brief 按名称借用文件内容，不分配副本。
 * @param[in] name 从首字节起可读。首字节只能是 ASCII 字母或数字，其余还允许点、下划线和短横线。区分大小写。
 * @param[in] name_bytes 名称长度，1 到 48 字节，不含 NUL。无需在名称后另放一个 NUL。
 * @param[out] out_file 非空可写的指针地址，接收只读内容的起点。文件被修改、换根或卸载后，原指针失效。
 * @param[out] out_bytes 非空可写的 64 位整数地址，接收实际文件字节数，允许为 0。
 * @return 成功返回 0。名称或参数无效返回 `-22`，名称合法但尚未挂载或找不到文件返回 `-2`。
 * 两个输出地址都有效时，失败分别写入空指针和 0。
 */
int32_t oslab_minifs_lookup(const uint8_t *name, uint64_t name_bytes,
                          const uint8_t **out_file, uint64_t *out_bytes);
/** @} */

/** @name 消息队列和子任务的完成通知
 * owner 和 source 为 0 时表示内核，非零时必须是存活任务号。
 * queue 使用完整的 64 位队列号，包括槽号和代次。
 * @{ */

/**
 * @brief 为指定所有者创建一个空队列。
 * @param[in] owner 传 0 表示内核，其他值须为存活任务的正编号。
 * @param[out] out_queue 内核中非空且按 8 字节对齐的可写地址。接收包含代次和槽号的完整 64 位队列号。
 * @return 成功返回 0。参数非法返回 `-22`，16 个槽都不可用时返回 `-28`。失败把有效输出清零。
 */
int32_t oslab_mq_create(uint64_t owner, uint64_t *out_queue);

/**
 * @brief 删除自己的队列，取消预约的完成通知，唤醒等待者。关联的子任务继续运行。
 * @param[in] owner 队列创建者。传 0 表示内核，其他值须为存活任务的正编号。
 * @param[in] queue 创建时得到的完整 64 位队列号，保留高位的代次。
 * @return 成功返回 0，旧编号立即失效。非所有者返回 `-1`，过期编号返回 `-43`，编码非法返回 `-22`。
 */
int32_t oslab_mq_destroy(uint64_t owner, uint64_t queue);

/**
 * @brief 把一条普通消息送入队尾，不等待空位。
 * @param[in] source 实际发送者的正任务号，任务须存活。传 0 表示内核发送。
 * @param[in] queue 目标队列的完整编号，须含代次，不能用已预约完成通知的队列。
 * @param[in] message 可读的 72 字节请求。`requested_kind` 为 0，正文为 0 到 64 字节，未用字节全部填零。
 * @return 成功返回 0，原缓冲区可以复用。非法消息返回 `-22`，队列已预约返回 `-16`，队满返回 `-11`。
 */
int32_t oslab_mq_send(uint64_t source, uint64_t queue, const struct oslab_mq_message *message);

/**
 * @brief 预约一条子任务完成通知，直到取走记录或取消关联。
 * @param[in] owner 存活的所有者任务号，大于 0，不能已有未解除的前台关联。
 * @param[in] queue 归所有者持有、为空且未预约的完整队列号。
 * @param[in] child 尚可运行的子任务正编号。同一子任务只能向一个队列报告结果。
 * @return 成功返回 0。任务参数非法返回 `-22`，队列非空或已有预约返回 `-16`。
 * @note 提前删除队列会取消通知，子任务仍可运行。
 */
int32_t oslab_task_bind_completion(uint64_t owner, uint64_t queue, uint64_t child);
/** @} */

#endif
