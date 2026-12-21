/** @file
 * @brief 启动记录打印完后，我们在内核入口请求关机。
 */

#include <oslab/framework.h>

/** @brief 启动汇编的最后一条日志打印完，立即请求固件正常关机。 */
_Noreturn void oslab_main(void) {
    /* 两个零分别选择关机和正常原因。只有请求未生效才会继续执行下面的停机路径。 */
    (void)oslab_sbi_system_reset(0, 0);
    for (;;)
        __asm__ volatile("wfi");
}
