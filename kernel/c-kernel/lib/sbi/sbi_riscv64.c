/** @file
 * @brief 按 RV64 SBI 约定绑定寄存器，执行 S 态的 ecall。
 */
#include "sbi_internal.h"

#if !defined(__riscv) || __riscv_xlen != 64
#error "sbi_riscv64.c must be compiled for RV64"
#endif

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
    return (struct oslab_sbi_raw_result){
        .error = (long)a0,
        .value = a1,
    };
}

/* 上面的 memory 约束作用于编译器。这里发出一条处理器真正执行的 fence。 */
void oslab_sbi_arch_fence_iorw(void)
{
    __asm__ volatile("fence iorw, iorw" ::: "memory");
}
