/** @file
 * @brief 对接 RV64 寄存器的内部接口。上层按扩展解释结果，汇编只传递机器字。
 */
#ifndef OSLAB_SBI_INTERNAL_H
/** @brief 同一编译单元只定义一次原始结果类型和底层调用接口。 */
#define OSLAB_SBI_INTERNAL_H

/** @brief 固件刚返回时的 a0 和 a1，先看 error 再决定能否读取 value。 */
struct oslab_sbi_raw_result {
    long error;          /**< a0 的有符号解释。0 表示成功，负数表示固件错误。 */
    unsigned long value; /**< a1 的原始位值。只有成功且该功能规定有结果时才能解释。 */
};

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
    unsigned long eid);

/** @brief 关机或复位前，约束处理器对内存和设备的访问顺序。串口排空由调用者另行完成。 */
void oslab_sbi_arch_fence_iorw(void);

#endif
