#![no_std]
//! 内核与用户程序共用的系统调用和数据布局。
//!
//! 用户程序把系统调用号写入 a7，参数依次写入 a0 到 a5，再执行 ecall。
//! 以 write(1, buf, 3) 为例，a7 是 64，a0 是 1，a1 是用户地址，a2 是 3。
//! 返回以后再读 a0，才能知道实际写了几个字节。
//!
//! 跨越用户态和内核的结构按 RV64 小端序存放。两边对字段的位置有相同的约定。
//! 结构中的用户地址要先检查范围和权限，再按页复制。

// 用户系统调用
/// 从前台输入读取字节，返回实际长度。
pub const SYS_READ: usize = 63;
/// 向标准输出或标准错误写字节，返回实际长度。
pub const SYS_WRITE: usize = 64;
/// 结束当前程序，不再返回。
pub const SYS_EXIT: usize = 93;
/// 按给定的秒和纳秒睡眠。
pub const SYS_SLEEP: usize = 101;
/// 放弃本次剩余时间，回到就绪队尾。
pub const SYS_YIELD: usize = 124;
/// 查询或移动堆尾，返回实际堆尾地址。
pub const SYS_BRK: usize = 214;
/// 创建队列，返回带代次的队列号。
pub const SYS_MQ_CREATE: usize = 1024;
/// 发送一条普通消息。
pub const SYS_MQ_SEND: usize = 1025;
/// 接收一条记录。没有记录时等待。
pub const SYS_MQ_RECV: usize = 1026;
/// 删除自己拥有的队列。
pub const SYS_MQ_DESTROY: usize = 1027;
/// 创建长度为 0 的文件。
pub const SYS_FILE_CREATE: usize = 1028;
/// 删除给定名称的文件。
pub const SYS_FILE_DELETE: usize = 1029;
/// 读整个文件，空间不足时不复制前缀。
pub const SYS_FILE_READ: usize = 1030;
/// 用新内容替换整个文件。成功返回 0。
pub const SYS_FILE_WRITE: usize = 1031;
/// 从当前 MiniFS 启动前台任务，返回新任务号。
pub const SYS_SPAWN: usize = 1032;
/// 选做。提交完整的 BGRA8888 帧。
pub const SYS_DISPLAY_SUBMIT: usize = 1033;
/// 选做。读输入事件，返回记录数。
pub const SYS_INPUT_READ: usize = 1034;
/// 选做。从给定槽号起查找下一项，跳过空槽。
pub const SYS_FILE_NEXT: usize = 1035;
/// 选做。按名称读取文件信息，不复制文件内容。
pub const SYS_FILE_STAT: usize = 1036;
/// 选做。给已有文件改名，保留原槽和内容。
pub const SYS_FILE_RENAME: usize = 1037;

// 错误号用正数定义。报告系统调用失败时取负，例如 -ENOENT 表示找不到文件。
/// 没有操作权限。
pub const EPERM: i64 = 1;
/// 文件、任务或映射不存在。
pub const ENOENT: i64 = 2;
/// 睡眠被中断。
pub const EINTR: i64 = 4;
/// 设备传输或复位失败。
pub const EIO: i64 = 5;
/// 参数过多，或总长度、栈上参数帧超限。
pub const E2BIG: i64 = 7;
/// 不能按课程约定的 ELF 格式装入程序。
pub const ENOEXEC: i64 = 8;
/// 流描述符非法，或调用者没有前台输入权。
pub const EBADF: i64 = 9;
/// 队列已满，或创建任务时没有空闲任务槽。
pub const EAGAIN: i64 = 11;
/// 内存不足。
pub const ENOMEM: i64 = 12;
/// 用户地址范围或权限有误。
pub const EFAULT: i64 = 14;
/// 对象仍在使用，或尚有未领的完成通知。
pub const EBUSY: i64 = 16;
/// 同名文件、映射或初始化结果已存在。
pub const EEXIST: i64 = 17;
/// 图形或输入设备不可用。
pub const ENODEV: i64 = 19;
/// 参数、标志、记录内容或编号编码无效。
pub const EINVAL: i64 = 22;
/// 文件内容超过数据槽容量。
pub const EFBIG: i64 = 27;
/// 没有可用的文件项或队列槽。
pub const ENOSPC: i64 = 28;
/// 文件名或单个参数过长。
pub const ENAMETOOLONG: i64 = 36;
/// 未知调用号，或尚未实现这个功能。
pub const ENOSYS: i64 = 38;
/// 队列已经删除，或队列号的代次已过期。
pub const EIDRM: i64 = 43;
/// 计算结果超出表示范围。
pub const EOVERFLOW: i64 = 75;
/// 读文件的缓冲区放不下整个文件。
pub const EMSGSIZE: i64 = 90;

// 用户地址和参数
/// 堆尾按字节移动，按页分配和归还。
pub const BRK_PAGE_SIZE: u32 = 4096;
/// 堆尾最高可到栈下保护页的起点 0x3ffffdf000。
pub const BRK_MAXIMUM: u64 = 274877771776;
/// 初始栈的上界 0x3fffff0000，不包含这个地址。
pub const USER_STACK_TOP: u64 = 274877841408;
/// 用户栈有 16 页。
pub const USER_STACK_SIZE: u32 = 65536;
/// 栈下的一页保持未映射。
pub const USER_STACK_GUARD_SIZE: u32 = 4096;
/// 参数个数包括程序名。
pub const USER_ARGC_MAX: u32 = 32;
/// 单个参数的长度不含末尾 NUL。
pub const USER_ARG_BYTES_MAX: u32 = 255;
/// 所有参数合计时算上每一个 NUL。
pub const USER_ARG_TOTAL_BYTES_MAX: u32 = 4096;
/// spawn 的 argc 包含程序名，另传的参数数组只有 argc - 1 项。
pub const SPAWN_MAXIMUM_ARGC_INCLUDING_ARGV0: u32 = 32;
/// 每个参数最多 255 字节，按 UTF-8 字节数计。
pub const SPAWN_MAXIMUM_ARGUMENT_BYTES_EXCLUDING_NUL: u32 = 255;
/// 包括程序名和所有终止字节。
pub const SPAWN_MAXIMUM_AGGREGATE_ARGUMENT_BYTES_INCLUDING_NULS: u32 = 4096;
/// 初始帧还包括指针、计数和对齐填充。
pub const SPAWN_MAXIMUM_INITIAL_FRAME_BYTES: u32 = 8192;
/// 任务号从正数中选取，0 留给内核。
pub const SPAWN_TASK_ID_MINIMUM: u32 = 1;
/// 返回值的最高位留给错误。一次开机内任务号不重复。
pub const SPAWN_TASK_ID_MAXIMUM: u64 = 9223372036854775807;

// 消息队列和完成通知
/// 一个内核中同时存在的队列总数上限。
pub const MQ_QUEUE_SLOTS: u32 = 16;
/// 每条队列最多保留的记录数。
pub const MQ_RECORDS_PER_QUEUE: u32 = 16;
/// 消息正文的最大字节数。实际长度可以为 0。
pub const MQ_PAYLOAD_BYTES: u32 = 64;
/// 队列号的低 32 位表示槽号。
pub const MQ_QUEUE_SLOT_BITS: u32 = 32;
/// 第 32 到 62 位表示代次。第 63 位为 0。
pub const MQ_QUEUE_GENERATION_BITS: u32 = 31;
/// 每个槽的初始代次为 1。
pub const MQ_QUEUE_GENERATION_MIN: u32 = 1;
/// 删除达到此代次的队列后，不再复用这个槽。
pub const MQ_QUEUE_GENERATION_MAX: u32 = 2147483647;
/// 接收记录表示普通消息。发送时 requested_kind 仍填 0。
pub const MQ_RECORD_KIND_ORDINARY: u32 = 1;
/// 由内核投递的子任务完成通知。
pub const MQ_RECORD_KIND_TASK_COMPLETION: u32 = 2;
/// 子任务调用了 exit。
pub const MQ_COMPLETION_REASON_NORMAL_EXIT: u32 = 1;
/// 子任务因用户异常而终止。
pub const MQ_COMPLETION_REASON_TASK_TRAP: u32 = 2;
/// 正常退出时，状态取 exit 参数的低 8 位。
pub const SPAWN_COMPLETION_REASON_NORMAL_EXIT: u32 = 1;
/// 用户异常终止时，状态固定为 -1。
pub const SPAWN_COMPLETION_REASON_TASK_TRAP: u32 = 2;
/// 异常终止通知中的状态值。
pub const SPAWN_TASK_TRAP_COMPLETION_STATUS: i32 = -1;

// MiniFS v2 格式
/// 开头八个字节，最后一个是 NUL。
pub const MINIFS_MAGIC: [u8; 8] = [79, 83, 76, 66, 70, 83, 50, 0];
/// 挂载时检查的版本号。
pub const MINIFS_VERSION: u32 = 2;
/// 固定头占镜像的前 64 字节。
pub const MINIFS_HEADER_SIZE: u32 = 64;
/// 文件项表紧跟在镜像头之后。
pub const MINIFS_ENTRY_TABLE_OFFSET: u32 = 64;
/// 每个文件项的字节数。
pub const MINIFS_ENTRY_SIZE: u32 = 64;
/// 空闲项仍保留数据偏移和容量。
pub const MINIFS_ENTRY_STATE_FREE: u32 = 0;
/// 文件已经存在，长度可以为 0。
pub const MINIFS_ENTRY_STATE_USED: u32 = 1;
/// 文件名最多 48 字节，按长度比较。
pub const MINIFS_NAME_BYTES: u32 = 48;
/// 数据区起点和每个槽的容量都按 4096 字节对齐。
pub const MINIFS_DATA_ALIGNMENT: u32 = 4096;

// 课程盘的取值。挂载其他镜像时读盘头和每个文件项，不能把下面的数当作格式限制。
/// 课程盘有 24 个普通槽和 3 个图形应用相关的专用槽。
pub const MINIFS_ENTRY_COUNT: u32 = 27;
/// 课程盘的头和项表能放进第一页，数据区从下一页开始。
pub const MINIFS_DATA_OFFSET: u32 = 4096;
/// 课程盘创建普通文件时使用 100 KiB 的空槽。已有文件读本项的 capacity。
pub const MINIFS_SLOT_SIZE: u32 = 102400;
/// 课程盘的字节数，包含不同大小的专用槽。
pub const MINIFS_IMAGE_SIZE: u32 = 37195776;

// 调用约定
/// a7 在通用寄存器数组中的下标。
pub const SYSCALL_NUMBER_REGISTER_INDEX: u32 = 17;
/// 从 a0 到 a5。
pub const SYSCALL_ARGUMENT_COUNT_MAX: u32 = 6;
/// a0 在通用寄存器数组中的下标。
pub const SYSCALL_RESULT_REGISTER_INDEX: u32 = 10;

/// 睡眠时长或剩余时长。
#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq, Default)]
pub struct oslab_timespec {
    /// 非负的整秒数。
    pub seconds: i64,
    /// 不足一秒的部分，取 0 到 999999999。
    pub nanoseconds: i64,
}
// 下面用数组长度在编译时核对 oslab_timespec 的布局。总长应为 16 字节，
// 再核对对齐要求和每个字段的字节偏移。任一数值不合，左右两侧的数组类型就不同。
const _: [(); 16] = [(); core::mem::size_of::<oslab_timespec>()];
const _: [(); 8] = [(); core::mem::align_of::<oslab_timespec>()];
const _: [(); 0] = [(); core::mem::offset_of!(oslab_timespec, seconds)];
const _: [(); 8] = [(); core::mem::offset_of!(oslab_timespec, nanoseconds)];

/// 发送方写入的 72 字节普通消息。
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct oslab_mq_message {
    /// 发送时固定填 0。接收记录里的 kind 才是 1。
    pub requested_kind: u32,
    /// 有效字节数，0 到 64。
    pub payload_length: u32,
    /// 正文可以包含零。未用的尾部字节填零。
    pub payload: [u8; 64],
}
// 下面用数组长度在编译时核对 oslab_mq_message 的布局。总长应为 72 字节，
// 再核对对齐要求和每个字段的字节偏移。任一数值不合，左右两侧的数组类型就不同。
const _: [(); 72] = [(); core::mem::size_of::<oslab_mq_message>()];
const _: [(); 8] = [(); core::mem::align_of::<oslab_mq_message>()];
const _: [(); 0] = [(); core::mem::offset_of!(oslab_mq_message, requested_kind)];
const _: [(); 4] = [(); core::mem::offset_of!(oslab_mq_message, payload_length)];
const _: [(); 8] = [(); core::mem::offset_of!(oslab_mq_message, payload)];

/// 接收方读到的 96 字节记录。
#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct oslab_mq_record {
    /// 1 为普通消息，2 为完成通知。
    pub kind: u32,
    /// 普通消息的正文长度。通知中为 0。
    pub payload_length: u32,
    /// 发送任务号或已结束的子任务号。内核发送普通消息时为 0。
    pub source_task_id: u64,
    /// 子任务退出状态。普通消息中为 0。
    pub completion_status: i32,
    /// 子任务结束原因。普通消息中为 0。
    pub completion_reason: u32,
    /// 固定为 0。
    pub reserved_zero: u64,
    /// 普通消息正文和填充，完成通知中全部为零。
    pub payload: [u8; 64],
}
// 下面用数组长度在编译时核对 oslab_mq_record 的布局。总长应为 96 字节，
// 再核对对齐要求和每个字段的字节偏移。任一数值不合，左右两侧的数组类型就不同。
const _: [(); 96] = [(); core::mem::size_of::<oslab_mq_record>()];
const _: [(); 8] = [(); core::mem::align_of::<oslab_mq_record>()];
const _: [(); 0] = [(); core::mem::offset_of!(oslab_mq_record, kind)];
const _: [(); 4] = [(); core::mem::offset_of!(oslab_mq_record, payload_length)];
const _: [(); 8] = [(); core::mem::offset_of!(oslab_mq_record, source_task_id)];
const _: [(); 16] = [(); core::mem::offset_of!(oslab_mq_record, completion_status)];
const _: [(); 20] = [(); core::mem::offset_of!(oslab_mq_record, completion_reason)];
const _: [(); 24] = [(); core::mem::offset_of!(oslab_mq_record, reserved_zero)];
const _: [(); 32] = [(); core::mem::offset_of!(oslab_mq_record, payload)];

/// 镜像头。起址可能未对齐，按字节读取各字段。条目数、普通槽大小和数据区位置都从这里读取。
#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq, Default)]
pub struct oslab_minifs_header {
    /// 八字节标识。
    pub magic: [u8; 8],
    /// 格式版本。
    pub version: u16,
    /// 镜像头的字节数。
    pub header_size: u16,
    /// 一个文件项的字节数。
    pub entry_size: u16,
    /// 文件项为名称预留的字节数。
    pub name_bytes: u16,
    /// 项数，包含空闲项。
    pub entry_count: u32,
    /// 创建普通文件时应选择的槽容量。
    pub slot_size: u32,
    /// 项表相对镜像首址的偏移。
    pub entry_table_offset: u64,
    /// 项表末端向上按页对齐。
    pub data_offset: u64,
    /// 整份镜像的字节数，必须和实际长度一致。
    pub image_size: u64,
    /// 本版为 0。
    pub flags: u32,
    /// 固定为 0。
    pub reserved0: u32,
    /// 固定为 0。
    pub reserved1: u64,
}
// 下面用数组长度在编译时核对 oslab_minifs_header 的布局。总长应为 64 字节，
// 再核对对齐要求和每个字段的字节偏移。任一数值不合，左右两侧的数组类型就不同。
const _: [(); 64] = [(); core::mem::size_of::<oslab_minifs_header>()];
const _: [(); 8] = [(); core::mem::align_of::<oslab_minifs_header>()];
const _: [(); 0] = [(); core::mem::offset_of!(oslab_minifs_header, magic)];
const _: [(); 8] = [(); core::mem::offset_of!(oslab_minifs_header, version)];
const _: [(); 10] = [(); core::mem::offset_of!(oslab_minifs_header, header_size)];
const _: [(); 12] = [(); core::mem::offset_of!(oslab_minifs_header, entry_size)];
const _: [(); 14] = [(); core::mem::offset_of!(oslab_minifs_header, name_bytes)];
const _: [(); 16] = [(); core::mem::offset_of!(oslab_minifs_header, entry_count)];
const _: [(); 20] = [(); core::mem::offset_of!(oslab_minifs_header, slot_size)];
const _: [(); 24] = [(); core::mem::offset_of!(oslab_minifs_header, entry_table_offset)];
const _: [(); 32] = [(); core::mem::offset_of!(oslab_minifs_header, data_offset)];
const _: [(); 40] = [(); core::mem::offset_of!(oslab_minifs_header, image_size)];
const _: [(); 48] = [(); core::mem::offset_of!(oslab_minifs_header, flags)];
const _: [(); 52] = [(); core::mem::offset_of!(oslab_minifs_header, reserved0)];
const _: [(); 56] = [(); core::mem::offset_of!(oslab_minifs_header, reserved1)];

/// 每个文件项占 64 字节。删除时只清除前 56 字节。
#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct oslab_minifs_entry {
    /// 0 表示空闲，1 表示已用。
    pub state: u8,
    /// 有效名称长度。
    pub name_length: u8,
    /// 固定为 0。
    pub reserved0: u16,
    /// 文件的实际字节数，不得超过本槽容量。
    pub file_length: u32,
    /// 按长度读取，未用字节为 0。
    pub name: [u8; 48],
    /// 相对于镜像首址的槽偏移。
    pub data_offset: u32,
    /// 当前槽的总字节数，各槽可以不同。
    pub capacity: u32,
}
// 下面用数组长度在编译时核对 oslab_minifs_entry 的布局。总长应为 64 字节，
// 再核对对齐要求和每个字段的字节偏移。任一数值不合，左右两侧的数组类型就不同。
const _: [(); 64] = [(); core::mem::size_of::<oslab_minifs_entry>()];
const _: [(); 4] = [(); core::mem::align_of::<oslab_minifs_entry>()];
const _: [(); 0] = [(); core::mem::offset_of!(oslab_minifs_entry, state)];
const _: [(); 1] = [(); core::mem::offset_of!(oslab_minifs_entry, name_length)];
const _: [(); 2] = [(); core::mem::offset_of!(oslab_minifs_entry, reserved0)];
const _: [(); 4] = [(); core::mem::offset_of!(oslab_minifs_entry, file_length)];
const _: [(); 8] = [(); core::mem::offset_of!(oslab_minifs_entry, name)];
const _: [(); 56] = [(); core::mem::offset_of!(oslab_minifs_entry, data_offset)];
const _: [(); 60] = [(); core::mem::offset_of!(oslab_minifs_entry, capacity)];

/// file_next 和 file_stat 返回的文件信息。只包含名称和长度，不含镜像内的偏移。
#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct oslab_file_info {
    /// 名称长度，1 到 48 字节，不含 NUL。
    pub name_length: u32,
    /// 文件的实际字节数，空文件为 0。
    pub file_length: u32,
    /// 只读前 name_length 字节。余下字节为零，满 48 字节时没有结束符。
    pub name: [u8; 48],
}
// 下面用数组长度在编译时核对 oslab_file_info 的布局。总长应为 56 字节，
// 再核对对齐要求和每个字段的字节偏移。任一数值不合，左右两侧的数组类型就不同。
const _: [(); 56] = [(); core::mem::size_of::<oslab_file_info>()];
const _: [(); 4] = [(); core::mem::align_of::<oslab_file_info>()];
const _: [(); 0] = [(); core::mem::offset_of!(oslab_file_info, name_length)];
const _: [(); 4] = [(); core::mem::offset_of!(oslab_file_info, file_length)];
const _: [(); 8] = [(); core::mem::offset_of!(oslab_file_info, name)];

/// 用户态传给 spawn 的额外参数。直接从内核创建任务时使用另一种布局。
#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq, Default)]
pub struct oslab_spawn_arg {
    /// 参数正文的用户虚拟地址。
    pub bytes: u64,
    /// 不含 NUL 的字节数，允许空串。
    pub length: u32,
    /// 固定为 0。
    pub reserved_zero: u32,
}
// 下面用数组长度在编译时核对 oslab_spawn_arg 的布局。总长应为 16 字节，
// 再核对对齐要求和每个字段的字节偏移。任一数值不合，左右两侧的数组类型就不同。
const _: [(); 16] = [(); core::mem::size_of::<oslab_spawn_arg>()];
const _: [(); 8] = [(); core::mem::align_of::<oslab_spawn_arg>()];
const _: [(); 0] = [(); core::mem::offset_of!(oslab_spawn_arg, bytes)];
const _: [(); 8] = [(); core::mem::offset_of!(oslab_spawn_arg, length)];
const _: [(); 12] = [(); core::mem::offset_of!(oslab_spawn_arg, reserved_zero)];
