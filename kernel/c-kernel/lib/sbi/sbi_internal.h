/** @file */
#ifndef OSLAB_SBI_INTERNAL_H
#define OSLAB_SBI_INTERNAL_H

/** 固件刚返回时的 a0 和 a1，先看 error 再决定能否读取 value。 */
struct oslab_sbi_raw_result {
    long error;
    unsigned long value;
};

/** 从 S 态执行 ecall。参数顺序与 a0 到 a7 一致。
 * 前六个位置传参数，空位填零。最后两个位置依次传功能号和扩展号。 */
struct oslab_sbi_raw_result oslab_sbi_arch_call(
    unsigned long arg0,
    unsigned long arg1,
    unsigned long arg2,
    unsigned long arg3,
    unsigned long arg4,
    unsigned long arg5,
    unsigned long fid,
    unsigned long eid);

/** 关机或复位前，为内存和设备访问建立顺序。 */
void oslab_sbi_arch_fence_iorw(void);

#endif
