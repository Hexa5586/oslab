/** @file
 * @brief 从内核入口到串口、行输入、固定堆和固件调用。
 *
 * 先在 src/main.c 找到 oslab_main()。实验一要写的三个函数在本页
 * “串口收发”一节。格式化输出和行输入都要用到它们，实现在 lib/uart/。
 */
#ifndef OSLAB_FRAMEWORK_H
#define OSLAB_FRAMEWORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <oslab/abi.h>
#include <oslab/platform.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 启动汇编已启用 Sv39，准备好栈和堆。内核从这里接手，不返回。 */
__attribute__((noreturn)) void oslab_main(void);

/** 固件交给启动汇编的设备树物理地址。先映射，再核对头部和长度。 */
extern uintptr_t oslab_firmware_dtb_phys;

/** @name 串口收发
 * 原样传递每个字节。回车、换行和退格都留给上层处理。
 * @{ */

/**
 * @brief 向串口提交一个字节。
 * @param[in] byte 要发出的原字节，范围 0 到 255。零、回车和换行也按原值发送。
 * @note 等待 THRE 置位后只写一次 THR。返回时线路可能还在发送，关机前另调 oslab_uart_flush()。
 */
void oslab_uart_put(uint8_t byte);

/**
 * @brief 轮询一次串口，查看是否有新字节。
 * @return DR 为 0 时立即返回 -1，不读 RBR。有数据时只读一次 RBR，返回 0 到 255。收到 NUL 返回 0。
 */
int32_t oslab_uart_try_get(void);

/**
 * @brief 等到 TEMT 置位，保证发送器中的最后一位也已送出。
 * @note 不发送新字节，也不等待宿主终端绘制字符。关机前可调用一次。
 */
void oslab_uart_flush(void);

/** @} */

/** @name 格式化输出和行输入
 * @{ */

/**
 * @brief 格式化一段文字，逐字节调用 oslab_uart_put()。不追加换行，也不等待排空。
 * @param[in] format 非空、以 NUL 结尾的格式串。用 `%%` 输出一个百分号。没有宽度、精度或长度修饰符。
 * @param ... 按格式串顺序传值。用 @c "%c" 和 @c "%d" 时传 `int`，用 @c "%u" 和 @c "%x" 时传 `unsigned int`。
 * @c "%c" 只取低 8 位。用 @c "%s" 时传以 NUL 结尾的字符串指针，空指针显示为 `(null)`。
 * @pre 实参与占位符的个数和类型必须匹配。不要直接传 64 位地址，库无法检查可变实参的类型。
 * @return 已交给串口的字节数。格式串为空指针、格式不支持或计数超过 `INT_MAX` 时返回 -1，已发出的内容仍然可见。
 */
int oslab_printf(const char *format, ...);

/** 轮询一次后，根据结果决定是否已经读完这一行。 */
enum oslab_line_result {
    OSLAB_LINE_PENDING = 0,      /**< 还没读到行尾，下次继续。 */
    OSLAB_LINE_READY = 1,        /**< 读到完整一行，缓冲区里不含行尾。 */
    OSLAB_LINE_OVERFLOW = 2,     /**< 行太长，已丢掉多余字节并读过行尾。 */
    OSLAB_LINE_NUL = 3,          /**< 刚读到 NUL。保留前面的字节，下次接着读同一行。 */
    OSLAB_LINE_BAD_ARGUMENT = 4, /**< 参数无效，没从串口取走字节。 */
};

/** 一行可能分好几次到达。两次 poll 之间请保留这个结构和缓冲区。 */
struct oslab_line_reader {
    char *buffer;    /**< 调用者提供的缓冲区。 */
    size_t capacity; /**< 总容量，含结尾的 NUL。 */
    size_t length;   /**< 当前内容的字节数，不计结尾的 NUL。 */
    bool discarding; /**< 本行已放不下，继续读到行尾为止。 */
    bool ready;      /**< 上一行仍可读取，下次 poll 再清空。 */
    bool skip_lf;    /**< 刚遇到 CR，若下一个字节是 LF，两者算一个行尾。 */
};

/**
 * @brief 用调用者提供的数组准备一个空行。
 * @param[out] reader 存放读取器的非空可写地址。每次轮询都传回同一个读取器。再次初始化会丢弃未读完的行。
 * @param[out] buffer 非空的可写字符数组。先写入一个 NUL，在读取器使用期间保持数组有效。
 * @param[in] capacity 可用字节数，范围从 1 到数组的实际大小，含末尾的 NUL。传 1 时只能装空行，传 64 时最多放 63 字节正文。
 * @return 成功返回 OSLAB_LINE_PENDING。任一指针为空或容量为 0 时，返回 OSLAB_LINE_BAD_ARGUMENT，不改写读取器或缓冲区。
 */
enum oslab_line_result oslab_line_reader_init(
    struct oslab_line_reader *reader,
    char *buffer,
    size_t capacity
);

/**
 * @brief 处理已经到达的字节。没有新输入时立即返回。
 * @param[in,out] reader 已初始化的非空读取器。保留未读完的行。上次若已到行尾，本次先清空缓冲区。
 * @param[out] out_length 非空可写的 `size_t` 地址。写入保留的正文字节数，范围为 0 到 `reader->capacity - 1`，不含结尾的 NUL。
 * @return OSLAB_LINE_PENDING 表示还没到行尾，OSLAB_LINE_READY 表示整行可用。
 * OSLAB_LINE_OVERFLOW 表示只留下能放下的前缀，已丢弃余下内容并读过行尾。
 * OSLAB_LINE_NUL 表示遇到零字节，下次接着读同一行。
 * OSLAB_LINE_BAD_ARGUMENT 表示参数无效，不取输入也不写出长度。
 * @note CR、LF、CRLF 都能结束一行。BS 和 DEL 每次删一个字节。读到行尾后，先用完这一行再轮询。
 */
enum oslab_line_result oslab_line_reader_poll(
    struct oslab_line_reader *reader,
    size_t *out_length
);

/** @} */

/** @name 固定的 16 MiB 内核堆
 * 启动时就能按字节分配。实验四管理物理页时要把这个区域留出来。
 * @{ */
#define OSLAB_KERNEL_HEAP_DEFAULT_ALIGNMENT ((size_t)16) /**< 默认按 16 字节对齐。 */
#define OSLAB_KERNEL_HEAP_MAX_ALIGNMENT ((size_t)4096)   /**< 最大对齐为一页。 */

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

/**
 * @brief 启动汇编建立高半区映射后调用一次，准备内核堆。
 * @return 首次成功返回 `true`。布局无效或重复调用返回 `false`，已有分配保持原样。
 */
bool oslab_heap_initialize(void);

/** @} */

/** @name 内存操作
 * 调用前要保证整段可读或可写。涉及用户地址时还要查页表、核对权限。
 * 填充和复制都返回原来的目的地址。
 * @{ */

/**
 * @brief 把一段内存填成相同的字节。
 * @param[out] destination 可写区首地址。
 * @param[in] value 取低 8 位作为填充值。例如传 -1 时每个字节都写成 255。
 * @param[in] bytes 要写的字节数，范围从 0 到可写区长度。0 表示不写。
 * @return 原目的地址 `destination`。
 */
void *memset(void *destination, int value, size_t bytes);
/**
 * @brief 按字节复制两段不重叠的内存。
 * @param[out] destination 可写目的区首地址。若两段可能重叠，请改用 memmove()。
 * @param[in] source 可读源区首地址。
 * @param[in] bytes 复制的字节数，从 0 到两段长度的较小值。0 表示不复制。
 * @return 原目的地址 `destination`。
 */
void *memcpy(void *destination, const void *source, size_t bytes);
/**
 * @brief 在两段可能重叠的内存之间复制，例如把一行文字向右挪一个字节。
 * @param[out] destination 可写目的区首地址，可以位于源区内。
 * @param[in] source 可读源区首地址，以复制前的内容为准。
 * @param[in] bytes 复制的字节数，从 0 到两段长度的较小值。0 表示不复制。
 * @return 原目的地址 `destination`。
 */
void *memmove(void *destination, const void *source, size_t bytes);
/**
 * @brief 按无符号字节顺序比较两段内存。零字节也参与比较。
 * @param[in] left 第一段可读内存的首地址。
 * @param[in] right 第二段可读内存的首地址。
 * @param[in] bytes 比较的字节数，从 0 到两段长度的较小值。
 * @return 全部相等或长度为 0 时返回 0。第一处差异中左边的字节更小时为负，更大时为正。
 */
int memcmp(const void *left, const void *right, size_t bytes);

/** @} */

/** @name 从 S 态调用 OpenSBI
 * a7 选扩展，a6 选功能。固件返回的错误值和用户系统调用的错误码分开解释。
 * @{ */
#define OSLAB_SBI_EID_BASE 0x10UL       /**< 查询版本和可用扩展。 */
#define OSLAB_SBI_EID_TIME 0x54494d45UL /**< 设置时钟中断。 */
#define OSLAB_SBI_EID_SRST 0x53525354UL /**< 关机或重启。 */
#define OSLAB_SBI_SRST_TYPE_SHUTDOWN UINT32_C(0) /**< 关机。 */
#define OSLAB_SBI_SRST_REASON_NONE UINT32_C(0)   /**< 正常结束。 */

#define OSLAB_SBI_SUCCESS 0L                    /**< 调用成功。 */
#define OSLAB_SBI_ERR_FAILED (-1L)              /**< 其他失败。 */
#define OSLAB_SBI_ERR_NOT_SUPPORTED (-2L)       /**< 不支持此操作。 */
#define OSLAB_SBI_ERR_INVALID_PARAM (-3L)       /**< 参数无效。 */
#define OSLAB_SBI_ERR_DENIED (-4L)              /**< 操作被拒绝。 */
#define OSLAB_SBI_ERR_INVALID_ADDRESS (-5L)     /**< 地址无效。 */
#define OSLAB_SBI_ERR_ALREADY_AVAILABLE (-6L)   /**< 已经可用。 */
#define OSLAB_SBI_ERR_ALREADY_STARTED (-7L)     /**< 已经启动。 */
#define OSLAB_SBI_ERR_ALREADY_STOPPED (-8L)     /**< 已经停止。 */
#define OSLAB_SBI_ERR_NO_SHMEM (-9L)            /**< 没有可用的共享内存。 */
#define OSLAB_SBI_ERR_INVALID_STATE (-10L)      /**< 当前状态不允许此操作。 */
#define OSLAB_SBI_ERR_BAD_RANGE (-11L)          /**< 范围无效。 */
#define OSLAB_SBI_ERR_TIMEOUT (-12L)            /**< 等待超时。 */
#define OSLAB_SBI_ERR_IO (-13L)                 /**< 输入输出失败。 */
#define OSLAB_SBI_ERR_DENIED_LOCKED (-14L)      /**< 目标已锁定，操作被拒绝。 */

/** 先检查 error。只有调用成功且该功能定义了结果时，才读取 value。 */
typedef struct OslabSbiRet {
    long error;          /**< a0 中的有符号状态值。 */
    unsigned long value; /**< a1 中的结果。 */
} OslabSbiRet;
/** @brief 对外接口沿用的 SBI 双字结果别名。先看 error，再根据具体调用解释 value。 */
typedef OslabSbiRet oslab_sbi_word_result_t;

/**
 * @brief 查询固件支持的 SBI 规范版本。
 * @return 先查 `error`。为 0 时，`value` 的第 30 至 24 位是主版本，低 24 位是次版本。出错时忽略 `value`。
 */
OslabSbiRet oslab_sbi_base_get_spec_version(void);
/**
 * @brief 向 BASE 查询一项扩展，区分“查询出错”和“查询成功但没有这项扩展”。
 * @param[in] eid 待查询的扩展号，按有符号 32 位整数扩展到机器字。例如 TIME 用 `0x54494d45`，SRST 用 `0x53525354`。
 * @return `error` 为 0 时，`value` 非零表示支持，零表示不支持。`error` 非零时忽略 `value`。
 */
OslabSbiRet oslab_sbi_base_probe_extension(unsigned long eid);
/**
 * @brief 设置下一次时钟中断的绝对期限。
 * @param[in] absolute_ticks 到期时 `time` 的读数，单位与 `rdtime` 相同，范围是整个 64 位无符号区间。
 * 希望再等 n 个计数单位时，先检查加法不溢出，再传当前读数加 n。全 1 用于将期限推至最远。
 * @return `error` 为 0 表示成功，否则给出固件错误码。忽略 `value`。
 */
OslabSbiRet oslab_sbi_time_set_timer(uint64_t absolute_ticks);
/**
 * @brief 请固件关机或重启。关机前要另行排空串口。
 * @param[in] reset_type 标准类型为 0（关机）、1（冷重启）和 2（热重启）。可用类型取决于固件。
 * @param[in] reset_reason 标准原因为 0（不指定原因）和 1（系统故障）。实验中正常关机时两个参数都传 0。
 * @return 成功时不返回。若收到返回值，读取 `error` 中的固件错误码，忽略 `value`。
 */
OslabSbiRet oslab_sbi_system_reset(uint32_t reset_type, uint32_t reset_reason);

/**
 * @brief 查询当前 SBI 固件的实现编号。
 * @return 出错时只读 error。成功时 error 为 0，value 标识所用固件。不要用它区分处理器型号。
 */
oslab_sbi_word_result_t oslab_sbi_get_impl_id(void);
/**
 * @brief 查询固件自身的版本号。
 * @return 出错时只读 error。成功时 error 为 0，value 由固件自行编码，不能套用 SBI 规范版本的位划分。
 */
oslab_sbi_word_result_t oslab_sbi_get_impl_version(void);
/**
 * @brief 通过固件读取处理器的厂商编号。
 * @return 出错时只读 error。成功时 error 为 0，value 对应当前 hart 的 mvendorid。
 */
oslab_sbi_word_result_t oslab_sbi_get_mvendorid(void);
/**
 * @brief 通过固件读取处理器的架构编号。
 * @return 出错时只读 error。成功时 error 为 0，value 对应当前 hart 的 marchid。
 */
oslab_sbi_word_result_t oslab_sbi_get_marchid(void);
/**
 * @brief 查询当前处理器的实现编号。
 * @return 出错时只读 error。成功时 error 为 0，value 对应当前 hart 的 mimpid，可用来区分同一种架构的不同实现。
 */
oslab_sbi_word_result_t oslab_sbi_get_mimpid(void);

/** @} */

#ifdef __cplusplus
}
#endif
#endif /* OSLAB_FRAMEWORK_H */
