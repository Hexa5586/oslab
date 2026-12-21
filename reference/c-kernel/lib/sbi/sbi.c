/** @file
 * @brief 选择 OpenSBI 扩展和功能。寄存器与 ecall 见 sbi_riscv64.c。
 */
#include "oslab/framework.h"
#include "sbi_internal.h"

_Static_assert(sizeof(long) == sizeof(uint64_t), "the SBI adapter requires RV64 LP64");
_Static_assert(sizeof(unsigned long) == sizeof(uint64_t), "the SBI adapter requires RV64 LP64");

/** @brief 放进 a6 的功能号。只在 a7 指定的扩展内部解释，不同扩展可以复用同一个编号。 */
enum {
    OSLAB_SBI_BASE_GET_SPEC_VERSION = 0,  /**< BASE 的规范版本查询。结果编码主、次版本，和固件自身的版本分开。 */
    OSLAB_SBI_BASE_GET_IMPL_ID = 1,       /**< BASE 的固件实现编号查询，用来识别提供服务的 SBI 实现。 */
    OSLAB_SBI_BASE_GET_IMPL_VERSION = 2,  /**< BASE 的实现版本查询，编码方式由该固件决定。 */
    OSLAB_SBI_BASE_PROBE_EXTENSION = 3,   /**< BASE 的扩展探测功能。在 a0 中指定待查扩展，a7 仍选择 BASE。 */
    OSLAB_SBI_BASE_GET_MVENDORID = 4,     /**< 通过 BASE 读处理器厂商编号，对应机器态寄存器 mvendorid。 */
    OSLAB_SBI_BASE_GET_MARCHID = 5,       /**< 通过 BASE 读处理器架构编号，对应机器态寄存器 marchid。 */
    OSLAB_SBI_BASE_GET_MIMPID = 6,        /**< 通过 BASE 读处理器实现编号，对应机器态寄存器 mimpid。 */
    OSLAB_SBI_TIME_SET_TIMER = 0,         /**< TIME 扩展的功能 0。把下一次时钟中断的绝对拍数传给固件。 */
    OSLAB_SBI_SRST_SYSTEM_RESET = 0,      /**< SRST 扩展的功能 0。与 TIME 用相同功能号，通过 a7 区分关机或复位请求。 */
};

/**
 * @brief 把一次 BASE 查询封装成公开的两字结果。
 * @param fid BASE 内部要执行的功能号。
 * @param arg0 探测时为要查询的扩展号，其余查询传 0。
 * @return error 保存固件状态。只有成功时才能按查询类型解释 value。
 */
static oslab_sbi_word_result_t oslab_sbi_base_result(
    unsigned long fid,
    unsigned long arg0)
{
    /* BASE 最多使用一个参数。即使探测的是 TIME，传给 a7 的扩展号也仍是 BASE。 */
    const struct oslab_sbi_raw_result raw =
        oslab_sbi_arch_call(arg0, 0, 0, 0, 0, 0, fid, OSLAB_SBI_EID_BASE);
    /* 保留两个寄存器的原始内容。错误时 a1 没有可依赖的含义，调用者先看 error。 */
    const oslab_sbi_word_result_t result = {
        .error = raw.error,
        .value = raw.value,
    };
    return result;
}

/**
 * @brief 查询固件支持的 SBI 规范版本。
 * @return error 为 0 时 value 的第 30 至 24 位为主版本，低 24 位为次版本。失败时忽略 value。
 */
OslabSbiRet oslab_sbi_base_get_spec_version(void)
{
    /* BASE 的功能 0 不带参数。第二个实参给 a0 补零，版本字段留给调用者拆分。 */
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_SPEC_VERSION, 0);
}

/**
 * @brief 向 BASE 查询当前固件是哪一种 SBI 实现。
 * @return error 为 0 时从 value 读取固件实现编号。失败时只看 error。
 */
oslab_sbi_word_result_t oslab_sbi_get_impl_id(void)
{
    /* 功能 1 返回固件实现编号。要解释下一项实现版本，先确定是哪一种固件。 */
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_IMPL_ID, 0);
}

/**
 * @brief 查询固件自身的版本，具体编码由实现决定。
 * @return error 为 0 时从 value 读取实现定义的版本值。失败时只看 error。
 */
oslab_sbi_word_result_t oslab_sbi_get_impl_version(void)
{
    /* 这里选择功能 2，不能套用功能 0 的主、次版本掩码。 */
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_IMPL_VERSION, 0);
}

/**
 * @brief 通过 BASE 查询特定扩展能否调用。
 * @param eid 待查扩展号，按有符号 32 位整数扩展到机器字。
 * @return error 为 0 时 value 非零表示可用，零表示不支持。查询失败时忽略 value。
 */
OslabSbiRet oslab_sbi_base_probe_extension(unsigned long eid)
{
    /* 待查的 eid 放入 a0。实际执行的仍是 BASE 的功能 3，因此 a7 保持为 BASE。 */
    return oslab_sbi_base_result(OSLAB_SBI_BASE_PROBE_EXTENSION, eid);
}

/**
 * @brief 请固件代读机器态的 mvendorid，识别当前处理器厂商。
 * @return error 为 0 时从 value 读取处理器厂商编号。失败时只看 error。
 */
oslab_sbi_word_result_t oslab_sbi_get_mvendorid(void)
{
    /* S 态通过功能 4 取厂商信息，无需直接访问机器态寄存器。 */
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_MVENDORID, 0);
}

/**
 * @brief 请固件代读机器态的 marchid，识别当前处理器架构。
 * @return error 为 0 时从 value 读取处理器架构编号。失败时只看 error。
 */
oslab_sbi_word_result_t oslab_sbi_get_marchid(void)
{
    /* 在 a6 选择功能 5，查询的是当前处理器，a0 不需要再给出 hart 编号。 */
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_MARCHID, 0);
}

/**
 * @brief 请固件代读机器态的 mimpid，区分同一架构的不同处理器实现。
 * @return error 为 0 时从 value 读取处理器实现编号。失败时只看 error。
 */
oslab_sbi_word_result_t oslab_sbi_get_mimpid(void)
{
    /* 功能 6 返回处理器实现编号，固件自身的实现编号要用功能 1 查询。 */
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_MIMPID, 0);
}

/**
 * @brief 指定下一次时钟中断的绝对时刻，替换固件此前的预约。
 * @param absolute_ticks 期望触发时 time 的 64 位读数，单位为拍。传 UINT64_MAX 推到最远。
 * @return error 为 0 表示设置成功，否则为固件错误码。此功能不用 value。
 */
OslabSbiRet oslab_sbi_time_set_timer(uint64_t absolute_ticks)
{
    /* RV64 的 a0 可以装下完整的 64 位期限。调用者应先把相对时长加到当前读数上。 */
    const struct oslab_sbi_raw_result raw = oslab_sbi_arch_call(
        (unsigned long)absolute_ticks,
        0,
        0,
        0,
        0,
        0,
        OSLAB_SBI_TIME_SET_TIMER,
        OSLAB_SBI_EID_TIME);
    return (oslab_sbi_word_result_t){
        .error = raw.error,
        .value = raw.value,
    };
}

/**
 * @brief 请求固件关机或重启，调用前自行排空串口。
 * @param reset_type 0 请求关机，1 请求冷重启，2 请求热重启，可用类型取决于固件。
 * @param reset_reason 0 表示不指定原因，1 表示系统故障。正常关机两个参数都传 0。
 * @return 成功时不返回。若固件拒绝，error 给出失败原因，忽略 value。
 */
OslabSbiRet oslab_sbi_system_reset(uint32_t reset_type, uint32_t reset_reason)
{
    struct oslab_sbi_raw_result raw;
    /* 先排好此前的内存和设备写入顺序，再让固件关机。串口是否已发完要另查。 */
    oslab_sbi_arch_fence_iorw();
    raw = oslab_sbi_arch_call(
        (unsigned long)reset_type,
        (unsigned long)reset_reason,
        0,
        0,
        0,
        0,
        OSLAB_SBI_SRST_SYSTEM_RESET,
        OSLAB_SBI_EID_SRST);
    /* 成功时固件应当接管机器。如果它意外返回成功，留在这里，不再运行内核。 */
    if (raw.error == OSLAB_SBI_SUCCESS) {
        for (;;) {
            __asm__ volatile("" ::: "memory");
        }
    }
    return (oslab_sbi_word_result_t){
        .error = raw.error,
        .value = raw.value,
    };
}
