/** @file
 * @brief 按 RV64 SBI 约定绑定寄存器，执行 S 态的 ecall。
 */
#include "sbi_internal.h"

#if !defined(__riscv) || __riscv_xlen != 64
#error "sbi_riscv64.c must be compiled for RV64"
#endif

/**
 * @brief 在 S 态执行一次 ecall。按扩展约定安排各参数，未用的位置传 0。
 * @param arg0 传入 a0 的第一个机器字，例如绝对时钟拍数。
 * @param arg1 传入 a1 的第二个机器字，例如复位原因。
 * @param arg2 传入 a2 的第三个机器字。
 * @param arg3 传入 a3 的第四个机器字。
 * @param arg4 传入 a4 的第五个机器字。
 * @param arg5 传入 a5 的第六个机器字。
 * @param fid 放入 a6，在所选扩展内部指定功能。
 * @param eid 放入 a7，选择 BASE、TIME 或 SRST 等扩展。
 * @return 固件若返回，原样带回 a0 中的状态和 a1 中的结果。
 */
struct oslab_sbi_raw_result oslab_sbi_arch_call(
    unsigned long arg0,
    unsigned long arg1,
    unsigned long arg2,
    unsigned long arg3,
    unsigned long arg4,
    unsigned long arg5,
    unsigned long fid,
    unsigned long eid)
{
    /* 同一对寄存器，进固件时传前两个参数，回来时放状态和结果。 */
    register unsigned long a0 __asm__("a0") = arg0;
    register unsigned long a1 __asm__("a1") = arg1;
    register unsigned long a2 __asm__("a2") = arg2;
    register unsigned long a3 __asm__("a3") = arg3;
    register unsigned long a4 __asm__("a4") = arg4;
    register unsigned long a5 __asm__("a5") = arg5;
    register unsigned long a6 __asm__("a6") = fid;
    register unsigned long a7 __asm__("a7") = eid;
    /* "+r" 告诉编译器 a0、a1 既读又写。memory 表示固件可能访问内存，
     * 让编译器保留调用前后的访问顺序。 */
    __asm__ volatile(
        "ecall"
        : "+r"(a0), "+r"(a1)
        : "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a6), "r"(a7)
        : "memory");
    /* a0 按有符号数解释才能保留负错误码。a1 交给上层按具体功能判断能否读取。 */
    return (struct oslab_sbi_raw_result){
        .error = (long)a0,
        .value = a1,
    };
}

/** @brief 在关机或复位前执行硬件屏障，把此前的读写排在后续内存和设备访问之前。 */
void oslab_sbi_arch_fence_iorw(void)
{
    /* memory 约束作用于编译器。这里还要让处理器执行 fence，覆盖内存读写和设备输入输出。 */
    __asm__ volatile("fence iorw, iorw" ::: "memory");
}
