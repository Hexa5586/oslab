/** @file
 * @brief 启动汇编把处理器交给我们的第一段 C 代码。
 */
#include <oslab/framework.h>
#include <oslab/lab_api.h>

/* 学生入口。到这里时，Sv39、正式栈和内核堆已经可用。
 * 启动代码没有为这个函数准备返回路径，所以即使什么也不做，也要留在循环里。 */
__attribute__((noreturn)) void oslab_main(void)
{
    /* 实验一在循环前用串口打印 Hello,World! */
    for (;;) {
        __asm__ volatile("wfi" ::: "memory");
    }
}
