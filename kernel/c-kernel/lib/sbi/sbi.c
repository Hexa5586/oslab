/** @file
 * @brief 选择 OpenSBI 扩展和功能。寄存器与 ecall 见 sbi_riscv64.c。
 */
#include "oslab/framework.h"
#include "sbi_internal.h"

_Static_assert(sizeof(long) == sizeof(uint64_t), "the SBI adapter requires RV64 LP64");
_Static_assert(sizeof(unsigned long) == sizeof(uint64_t), "the SBI adapter requires RV64 LP64");

/* a6 里的功能号只在当前扩展中有意义。TIME 和 SRST 都使用功能 0。
 * 选择哪一个扩展，要看 a7 里的扩展号。 */
enum {
    OSLAB_SBI_BASE_GET_SPEC_VERSION = 0,
    OSLAB_SBI_BASE_GET_IMPL_ID = 1,
    OSLAB_SBI_BASE_GET_IMPL_VERSION = 2,
    OSLAB_SBI_BASE_PROBE_EXTENSION = 3,
    OSLAB_SBI_BASE_GET_MVENDORID = 4,
    OSLAB_SBI_BASE_GET_MARCHID = 5,
    OSLAB_SBI_BASE_GET_MIMPID = 6,
    OSLAB_SBI_TIME_SET_TIMER = 0,
    OSLAB_SBI_SRST_SYSTEM_RESET = 0,
};

/** BASE 查询最多用一个参数。查询扩展时，arg0 是要查的扩展号，
 * a7 仍然选 BASE。其他查询连 arg0 也填 0。 */
static oslab_sbi_word_result_t oslab_sbi_base_result(
    unsigned long fid,
    unsigned long arg0)
{
    const struct oslab_sbi_raw_result raw =
        oslab_sbi_arch_call(arg0, 0, 0, 0, 0, 0, fid, OSLAB_SBI_EID_BASE);
    const oslab_sbi_word_result_t result = {
        .error = raw.error,
        .value = raw.value,
    };
    return result;
}

OslabSbiRet oslab_sbi_base_get_spec_version(void)
{
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_SPEC_VERSION, 0);
}

oslab_sbi_word_result_t oslab_sbi_get_impl_id(void)
{
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_IMPL_ID, 0);
}

oslab_sbi_word_result_t oslab_sbi_get_impl_version(void)
{
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_IMPL_VERSION, 0);
}

OslabSbiRet oslab_sbi_base_probe_extension(unsigned long eid)
{
    return oslab_sbi_base_result(OSLAB_SBI_BASE_PROBE_EXTENSION, eid);
}

oslab_sbi_word_result_t oslab_sbi_get_mvendorid(void)
{
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_MVENDORID, 0);
}

oslab_sbi_word_result_t oslab_sbi_get_marchid(void)
{
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_MARCHID, 0);
}

oslab_sbi_word_result_t oslab_sbi_get_mimpid(void)
{
    return oslab_sbi_base_result(OSLAB_SBI_BASE_GET_MIMPID, 0);
}

/* 这里把截止时刻放进 a0。等待多久、下次定在哪个时刻，都由调用者决定。 */
OslabSbiRet oslab_sbi_time_set_timer(uint64_t absolute_ticks)
{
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
