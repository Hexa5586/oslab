/** @file
 * @brief 内核与用户程序共用的系统调用和数据布局。
 *
 * 用户程序把系统调用号写入 a7，参数依次写入 a0 到 a5，再执行 ecall。
 * 以 write(1, buf, 3) 为例，a7 是 64，a0 是 1，a1 是用户地址，a2 是 3。
 * 返回以后再读 a0，才能知道实际写了几个字节。
 *
 * 跨越用户态和内核的结构按 RV64 小端序存放。两边对字段的位置有相同的约定。
 * 结构中的用户地址要先检查范围和权限，再按页复制。
 */
#ifndef OSLAB_ABI_H
#define OSLAB_ABI_H

#include <stddef.h>
#include <stdint.h>

/** @name 用户系统调用
 * @{ */
/** 从前台输入读取字节，返回实际长度。 */
#define OSLAB_SYS_READ 63
/** 向标准输出或标准错误写字节，返回实际长度。 */
#define OSLAB_SYS_WRITE 64
/** 结束当前程序，不再返回。 */
#define OSLAB_SYS_EXIT 93
/** 按给定的秒和纳秒睡眠。 */
#define OSLAB_SYS_SLEEP 101
/** 放弃本次剩余时间，回到就绪队尾。 */
#define OSLAB_SYS_YIELD 124
/** 查询或移动堆尾，返回实际堆尾地址。 */
#define OSLAB_SYS_BRK 214
/** 创建队列，返回带代次的队列号。 */
#define OSLAB_SYS_MQ_CREATE 1024
/** 发送一条普通消息。 */
#define OSLAB_SYS_MQ_SEND 1025
/** 接收一条记录。没有记录时等待。 */
#define OSLAB_SYS_MQ_RECV 1026
/** 删除自己拥有的队列。 */
#define OSLAB_SYS_MQ_DESTROY 1027
/** 创建长度为 0 的文件。 */
#define OSLAB_SYS_FILE_CREATE 1028
/** 删除给定名称的文件。 */
#define OSLAB_SYS_FILE_DELETE 1029
/** 读整个文件，空间不足时不复制前缀。 */
#define OSLAB_SYS_FILE_READ 1030
/** 用新内容替换整个文件。成功返回 0。 */
#define OSLAB_SYS_FILE_WRITE 1031
/** 从当前 MiniFS 启动前台任务，返回新任务号。 */
#define OSLAB_SYS_SPAWN 1032
/** 选做。提交完整的 BGRA8888 帧。 */
#define OSLAB_SYS_DISPLAY_SUBMIT 1033
/** 选做。读输入事件，返回记录数。 */
#define OSLAB_SYS_INPUT_READ 1034
/** 选做。从给定槽号起查找下一项，跳过空槽。 */
#define OSLAB_SYS_FILE_NEXT 1035
/** 选做。按名称读取文件信息，不复制文件内容。 */
#define OSLAB_SYS_FILE_STAT 1036
/** 选做。给已有文件改名，保留原槽和内容。 */
#define OSLAB_SYS_FILE_RENAME 1037
/** @} */

/** @name 错误号用正数定义。报告系统调用失败时取负，例如 -ENOENT 表示找不到文件。
 * @{ */
/** 没有操作权限。 */
#define OSLAB_EPERM 1
/** 文件、任务或映射不存在。 */
#define OSLAB_ENOENT 2
/** 睡眠被中断。 */
#define OSLAB_EINTR 4
/** 设备传输或复位失败。 */
#define OSLAB_EIO 5
/** 参数过多，或总长度、栈上参数帧超限。 */
#define OSLAB_E2BIG 7
/** 不能按课程约定的 ELF 格式装入程序。 */
#define OSLAB_ENOEXEC 8
/** 流描述符非法，或调用者没有前台输入权。 */
#define OSLAB_EBADF 9
/** 队列已满，或创建任务时没有空闲任务槽。 */
#define OSLAB_EAGAIN 11
/** 内存不足。 */
#define OSLAB_ENOMEM 12
/** 用户地址范围或权限有误。 */
#define OSLAB_EFAULT 14
/** 对象仍在使用，或尚有未领的完成通知。 */
#define OSLAB_EBUSY 16
/** 同名文件、映射或初始化结果已存在。 */
#define OSLAB_EEXIST 17
/** 图形或输入设备不可用。 */
#define OSLAB_ENODEV 19
/** 参数、标志、记录内容或编号编码无效。 */
#define OSLAB_EINVAL 22
/** 文件内容超过数据槽容量。 */
#define OSLAB_EFBIG 27
/** 没有可用的文件项或队列槽。 */
#define OSLAB_ENOSPC 28
/** 文件名或单个参数过长。 */
#define OSLAB_ENAMETOOLONG 36
/** 未知调用号，或尚未实现这个功能。 */
#define OSLAB_ENOSYS 38
/** 队列已经删除，或队列号的代次已过期。 */
#define OSLAB_EIDRM 43
/** 计算结果超出表示范围。 */
#define OSLAB_EOVERFLOW 75
/** 读文件的缓冲区放不下整个文件。 */
#define OSLAB_EMSGSIZE 90
/** @} */

/** @name 用户地址和参数
 * @{ */
/** 堆尾按字节移动，按页分配和归还。 */
#define OSLAB_BRK_PAGE_SIZE 4096U
/** 堆尾最高可到栈下保护页的起点 0x3ffffdf000。 */
#define OSLAB_BRK_MAXIMUM 274877771776ULL
/** 初始栈的上界 0x3fffff0000，不包含这个地址。 */
#define OSLAB_USER_STACK_TOP 274877841408ULL
/** 用户栈有 16 页。 */
#define OSLAB_USER_STACK_SIZE 65536U
/** 栈下的一页保持未映射。 */
#define OSLAB_USER_STACK_GUARD_SIZE 4096U
/** 参数个数包括程序名。 */
#define OSLAB_USER_ARGC_MAX 32U
/** 单个参数的长度不含末尾 NUL。 */
#define OSLAB_USER_ARG_BYTES_MAX 255U
/** 所有参数合计时算上每一个 NUL。 */
#define OSLAB_USER_ARG_TOTAL_BYTES_MAX 4096U
/** spawn 的 argc 包含程序名，另传的参数数组只有 argc - 1 项。 */
#define OSLAB_SPAWN_MAXIMUM_ARGC_INCLUDING_ARGV0 32U
/** 每个参数最多 255 字节，按 UTF-8 字节数计。 */
#define OSLAB_SPAWN_MAXIMUM_ARGUMENT_BYTES_EXCLUDING_NUL 255U
/** 包括程序名和所有终止字节。 */
#define OSLAB_SPAWN_MAXIMUM_AGGREGATE_ARGUMENT_BYTES_INCLUDING_NULS 4096U
/** 初始帧还包括指针、计数和对齐填充。 */
#define OSLAB_SPAWN_MAXIMUM_INITIAL_FRAME_BYTES 8192U
/** 任务号从正数中选取，0 留给内核。 */
#define OSLAB_SPAWN_TASK_ID_MINIMUM 1U
/** 返回值的最高位留给错误。一次开机内任务号不重复。 */
#define OSLAB_SPAWN_TASK_ID_MAXIMUM 9223372036854775807ULL
/** @} */

/** @name 消息队列和完成通知
 * @{ */
/** 一个内核中同时存在的队列总数上限。 */
#define OSLAB_MQ_QUEUE_SLOTS 16U
/** 每条队列最多保留的记录数。 */
#define OSLAB_MQ_RECORDS_PER_QUEUE 16U
/** 消息正文的最大字节数。实际长度可以为 0。 */
#define OSLAB_MQ_PAYLOAD_BYTES 64U
/** 队列号的低 32 位表示槽号。 */
#define OSLAB_MQ_QUEUE_SLOT_BITS 32U
/** 第 32 到 62 位表示代次。第 63 位为 0。 */
#define OSLAB_MQ_QUEUE_GENERATION_BITS 31U
/** 每个槽的初始代次为 1。 */
#define OSLAB_MQ_QUEUE_GENERATION_MIN 1U
/** 删除达到此代次的队列后，不再复用这个槽。 */
#define OSLAB_MQ_QUEUE_GENERATION_MAX 2147483647U
/** 接收记录表示普通消息。发送时 requested_kind 仍填 0。 */
#define OSLAB_MQ_RECORD_KIND_ORDINARY 1U
/** 由内核投递的子任务完成通知。 */
#define OSLAB_MQ_RECORD_KIND_TASK_COMPLETION 2U
/** 子任务调用了 exit。 */
#define OSLAB_MQ_COMPLETION_REASON_NORMAL_EXIT 1U
/** 子任务因用户异常而终止。 */
#define OSLAB_MQ_COMPLETION_REASON_TASK_TRAP 2U
/** 正常退出时，状态取 exit 参数的低 8 位。 */
#define OSLAB_SPAWN_COMPLETION_REASON_NORMAL_EXIT 1U
/** 用户异常终止时，状态固定为 -1。 */
#define OSLAB_SPAWN_COMPLETION_REASON_TASK_TRAP 2U
/** 异常终止通知中的状态值。 */
#define OSLAB_SPAWN_TASK_TRAP_COMPLETION_STATUS -1
/** @} */

/** @name MiniFS v2 格式
 * @{ */
/** 开头八个字节，最后一个是 NUL。 */
#define OSLAB_MINIFS_MAGIC_INITIALIZER {0x4f, 0x53, 0x4c, 0x42, 0x46, 0x53, 0x32, 0x00}
/** 挂载时检查的版本号。 */
#define OSLAB_MINIFS_VERSION 2U
/** 固定头占镜像的前 64 字节。 */
#define OSLAB_MINIFS_HEADER_SIZE 64U
/** 文件项表紧跟在镜像头之后。 */
#define OSLAB_MINIFS_ENTRY_TABLE_OFFSET 64U
/** 每个文件项的字节数。 */
#define OSLAB_MINIFS_ENTRY_SIZE 64U
/** 空闲项仍保留数据偏移和容量。 */
#define OSLAB_MINIFS_ENTRY_STATE_FREE 0U
/** 文件已经存在，长度可以为 0。 */
#define OSLAB_MINIFS_ENTRY_STATE_USED 1U
/** 文件名最多 48 字节，按长度比较。 */
#define OSLAB_MINIFS_NAME_BYTES 48U
/** 数据区起点和每个槽的容量都按 4096 字节对齐。 */
#define OSLAB_MINIFS_DATA_ALIGNMENT 4096U
/** @} */

/** @name 课程盘的取值。挂载其他镜像时读盘头和每个文件项，不能把下面的数当作格式限制。
 * @{ */
/** 课程盘有 24 个普通槽和 3 个图形应用相关的专用槽。 */
#define OSLAB_MINIFS_ENTRY_COUNT 27U
/** 课程盘的头和项表能放进第一页，数据区从下一页开始。 */
#define OSLAB_MINIFS_DATA_OFFSET 4096U
/** 课程盘创建普通文件时使用 100 KiB 的空槽。已有文件读本项的 capacity。 */
#define OSLAB_MINIFS_SLOT_SIZE 102400U
/** 课程盘的字节数，包含不同大小的专用槽。 */
#define OSLAB_MINIFS_IMAGE_SIZE 37195776U
/** @} */

/** @name 调用约定
 * @{ */
/** a7 在通用寄存器数组中的下标。 */
#define OSLAB_SYSCALL_NUMBER_REGISTER_INDEX 17U
/** 从 a0 到 a5。 */
#define OSLAB_SYSCALL_ARGUMENT_COUNT_MAX 6U
/** a0 在通用寄存器数组中的下标。 */
#define OSLAB_SYSCALL_RESULT_REGISTER_INDEX 10U
/** @} */

/** 睡眠时长或剩余时长。 */
struct oslab_timespec {
    int64_t seconds; /**< 非负的整秒数。 */
    int64_t nanoseconds; /**< 不足一秒的部分，取 0 到 999999999。 */
};
_Static_assert(sizeof(struct oslab_timespec) == 16, "oslab_timespec size");
_Static_assert(_Alignof(struct oslab_timespec) == 8, "oslab_timespec alignment");
_Static_assert(offsetof(struct oslab_timespec, seconds) == 0, "oslab_timespec.seconds offset");
_Static_assert(offsetof(struct oslab_timespec, nanoseconds) == 8, "oslab_timespec.nanoseconds offset");

/** 发送方写入的 72 字节普通消息。 */
struct oslab_mq_message {
    _Alignas(8) uint32_t requested_kind; /**< 发送时固定填 0。接收记录里的 kind 才是 1。 */
    uint32_t payload_length; /**< 有效字节数，0 到 64。 */
    uint8_t payload[64]; /**< 正文可以包含零。未用的尾部字节填零。 */
};
_Static_assert(sizeof(struct oslab_mq_message) == 72, "oslab_mq_message size");
_Static_assert(_Alignof(struct oslab_mq_message) == 8, "oslab_mq_message alignment");
_Static_assert(offsetof(struct oslab_mq_message, requested_kind) == 0, "oslab_mq_message.requested_kind offset");
_Static_assert(offsetof(struct oslab_mq_message, payload_length) == 4, "oslab_mq_message.payload_length offset");
_Static_assert(offsetof(struct oslab_mq_message, payload) == 8, "oslab_mq_message.payload offset");

/** 接收方读到的 96 字节记录。 */
struct oslab_mq_record {
    uint32_t kind; /**< 1 为普通消息，2 为完成通知。 */
    uint32_t payload_length; /**< 普通消息的正文长度。通知中为 0。 */
    uint64_t source_task_id; /**< 发送任务号或已结束的子任务号。内核发送普通消息时为 0。 */
    int32_t completion_status; /**< 子任务退出状态。普通消息中为 0。 */
    uint32_t completion_reason; /**< 子任务结束原因。普通消息中为 0。 */
    uint64_t reserved_zero; /**< 固定为 0。 */
    uint8_t payload[64]; /**< 普通消息正文和填充，完成通知中全部为零。 */
};
_Static_assert(sizeof(struct oslab_mq_record) == 96, "oslab_mq_record size");
_Static_assert(_Alignof(struct oslab_mq_record) == 8, "oslab_mq_record alignment");
_Static_assert(offsetof(struct oslab_mq_record, kind) == 0, "oslab_mq_record.kind offset");
_Static_assert(offsetof(struct oslab_mq_record, payload_length) == 4, "oslab_mq_record.payload_length offset");
_Static_assert(offsetof(struct oslab_mq_record, source_task_id) == 8, "oslab_mq_record.source_task_id offset");
_Static_assert(offsetof(struct oslab_mq_record, completion_status) == 16, "oslab_mq_record.completion_status offset");
_Static_assert(offsetof(struct oslab_mq_record, completion_reason) == 20, "oslab_mq_record.completion_reason offset");
_Static_assert(offsetof(struct oslab_mq_record, reserved_zero) == 24, "oslab_mq_record.reserved_zero offset");
_Static_assert(offsetof(struct oslab_mq_record, payload) == 32, "oslab_mq_record.payload offset");

/** 镜像头。起址可能未对齐，按字节读取各字段。条目数、普通槽大小和数据区位置都从这里读取。 */
struct oslab_minifs_header {
    uint8_t magic[8]; /**< 八字节标识。 */
    uint16_t version; /**< 格式版本。 */
    uint16_t header_size; /**< 镜像头的字节数。 */
    uint16_t entry_size; /**< 一个文件项的字节数。 */
    uint16_t name_bytes; /**< 文件项为名称预留的字节数。 */
    uint32_t entry_count; /**< 项数，包含空闲项。 */
    uint32_t slot_size; /**< 创建普通文件时应选择的槽容量。 */
    uint64_t entry_table_offset; /**< 项表相对镜像首址的偏移。 */
    uint64_t data_offset; /**< 项表末端向上按页对齐。 */
    uint64_t image_size; /**< 整份镜像的字节数，必须和实际长度一致。 */
    uint32_t flags; /**< 本版为 0。 */
    uint32_t reserved0; /**< 固定为 0。 */
    uint64_t reserved1; /**< 固定为 0。 */
};
_Static_assert(sizeof(struct oslab_minifs_header) == 64, "oslab_minifs_header size");
_Static_assert(_Alignof(struct oslab_minifs_header) == 8, "oslab_minifs_header alignment");
_Static_assert(offsetof(struct oslab_minifs_header, magic) == 0, "oslab_minifs_header.magic offset");
_Static_assert(offsetof(struct oslab_minifs_header, version) == 8, "oslab_minifs_header.version offset");
_Static_assert(offsetof(struct oslab_minifs_header, header_size) == 10, "oslab_minifs_header.header_size offset");
_Static_assert(offsetof(struct oslab_minifs_header, entry_size) == 12, "oslab_minifs_header.entry_size offset");
_Static_assert(offsetof(struct oslab_minifs_header, name_bytes) == 14, "oslab_minifs_header.name_bytes offset");
_Static_assert(offsetof(struct oslab_minifs_header, entry_count) == 16, "oslab_minifs_header.entry_count offset");
_Static_assert(offsetof(struct oslab_minifs_header, slot_size) == 20, "oslab_minifs_header.slot_size offset");
_Static_assert(offsetof(struct oslab_minifs_header, entry_table_offset) == 24, "oslab_minifs_header.entry_table_offset offset");
_Static_assert(offsetof(struct oslab_minifs_header, data_offset) == 32, "oslab_minifs_header.data_offset offset");
_Static_assert(offsetof(struct oslab_minifs_header, image_size) == 40, "oslab_minifs_header.image_size offset");
_Static_assert(offsetof(struct oslab_minifs_header, flags) == 48, "oslab_minifs_header.flags offset");
_Static_assert(offsetof(struct oslab_minifs_header, reserved0) == 52, "oslab_minifs_header.reserved0 offset");
_Static_assert(offsetof(struct oslab_minifs_header, reserved1) == 56, "oslab_minifs_header.reserved1 offset");

/** 每个文件项占 64 字节。删除时只清除前 56 字节。 */
struct oslab_minifs_entry {
    uint8_t state; /**< 0 表示空闲，1 表示已用。 */
    uint8_t name_length; /**< 有效名称长度。 */
    uint16_t reserved0; /**< 固定为 0。 */
    uint32_t file_length; /**< 文件的实际字节数，不得超过本槽容量。 */
    uint8_t name[48]; /**< 按长度读取，未用字节为 0。 */
    uint32_t data_offset; /**< 相对于镜像首址的槽偏移。 */
    uint32_t capacity; /**< 当前槽的总字节数，各槽可以不同。 */
};
_Static_assert(offsetof(struct oslab_minifs_entry, capacity) == 60, "oslab_minifs_entry.capacity offset");
_Static_assert(sizeof(struct oslab_minifs_entry) == 64, "oslab_minifs_entry size");
_Static_assert(_Alignof(struct oslab_minifs_entry) == 4, "oslab_minifs_entry alignment");
_Static_assert(offsetof(struct oslab_minifs_entry, state) == 0, "oslab_minifs_entry.state offset");
_Static_assert(offsetof(struct oslab_minifs_entry, name_length) == 1, "oslab_minifs_entry.name_length offset");
_Static_assert(offsetof(struct oslab_minifs_entry, reserved0) == 2, "oslab_minifs_entry.reserved0 offset");
_Static_assert(offsetof(struct oslab_minifs_entry, file_length) == 4, "oslab_minifs_entry.file_length offset");
_Static_assert(offsetof(struct oslab_minifs_entry, name) == 8, "oslab_minifs_entry.name offset");
_Static_assert(offsetof(struct oslab_minifs_entry, data_offset) == 56, "oslab_minifs_entry.data_offset offset");

/** file_next 和 file_stat 返回的文件信息。只包含名称和长度，不含镜像内的偏移。 */
struct oslab_file_info {
    uint32_t name_length; /**< 名称长度，1 到 48 字节，不含 NUL。 */
    uint32_t file_length; /**< 文件的实际字节数，空文件为 0。 */
    uint8_t name[48];     /**< 只读前 name_length 字节。余下字节为零，满 48 字节时没有结束符。 */
};
_Static_assert(sizeof(struct oslab_file_info) == 56, "oslab_file_info size");
_Static_assert(_Alignof(struct oslab_file_info) == 4, "oslab_file_info alignment");
_Static_assert(offsetof(struct oslab_file_info, name_length) == 0, "oslab_file_info.name_length offset");
_Static_assert(offsetof(struct oslab_file_info, file_length) == 4, "oslab_file_info.file_length offset");
_Static_assert(offsetof(struct oslab_file_info, name) == 8, "oslab_file_info.name offset");

/** 用户态传给 spawn 的额外参数。直接从内核创建任务时使用另一种布局。 */
struct oslab_spawn_arg {
    uint64_t bytes; /**< 参数正文的用户虚拟地址。 */
    uint32_t length; /**< 不含 NUL 的字节数，允许空串。 */
    uint32_t reserved_zero; /**< 固定为 0。 */
};
_Static_assert(sizeof(struct oslab_spawn_arg) == 16, "oslab_spawn_arg size");
_Static_assert(_Alignof(struct oslab_spawn_arg) == 8, "oslab_spawn_arg alignment");
_Static_assert(offsetof(struct oslab_spawn_arg, bytes) == 0, "oslab_spawn_arg.bytes offset");
_Static_assert(offsetof(struct oslab_spawn_arg, length) == 8, "oslab_spawn_arg.length offset");
_Static_assert(offsetof(struct oslab_spawn_arg, reserved_zero) == 12, "oslab_spawn_arg.reserved_zero offset");

#endif /* OSLAB_ABI_H */
