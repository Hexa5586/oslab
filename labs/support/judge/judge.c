/* 所有日志格式与直接调用协议均公开，不使用学生UART发送诊断。
 * 低层obj不含用例、断言或协议；受测UART窗口完全禁止调用这些日志函数。 */
#include "protocol.h"
extern void oslab_uart_put(uint8_t), oslab_uart_flush(void);
extern int32_t oslab_uart_try_get(void);
extern void oslab_course_missing_uart_put(uint8_t);
extern void oslab_course_missing_uart_flush(void);
extern int32_t oslab_course_missing_uart_get(void);
int oslab_judge_require_uart(unsigned functions) {
    const char *missing = 0;
    if ((functions & OSLAB_JUDGE_UART_PUT) && oslab_uart_put == oslab_course_missing_uart_put)
        missing = "oslab_uart_put 尚未实现";
    else if ((functions & OSLAB_JUDGE_UART_GET) && oslab_uart_try_get == oslab_course_missing_uart_get)
        missing = "oslab_uart_try_get 尚未实现";
    else if ((functions & OSLAB_JUDGE_UART_FLUSH) && oslab_uart_flush == oslab_course_missing_uart_flush)
        missing = "oslab_uart_flush 尚未实现";
    if (!missing) return 1;
    oslab_judge_case_incomplete("UNIMPLEMENTED", missing);
    return 0;
}
extern struct sbi_ret { long error; unsigned long value; } oslab_sbi_system_reset(uint32_t,uint32_t);
void oslab_judge_text(const char *s) { while (*s) oslab_judge_aux_uart_put((uint8_t)*s++); }
void oslab_judge_u64(uint64_t value) {
    char digits[20]; unsigned n=0;
    do { digits[n++]=(char)('0'+value%10); value/=10; } while(value);
    while(n) oslab_judge_aux_uart_put((uint8_t)digits[--n]);
}
void oslab_judge_fact(const char *field,uint64_t value) {
    oslab_judge_text("[OSLAB JUDGE FACT] "); oslab_judge_text(field);
    oslab_judge_text("="); oslab_judge_u64(value); oslab_judge_text("\n");
}
void oslab_judge_signed_fact(const char *field,int64_t value) {
    oslab_judge_text("[OSLAB JUDGE FACT] "); oslab_judge_text(field);
    oslab_judge_text("=");
    /* 先转无符号再取模意义的相反数，INT64_MIN也不会触发有符号溢出。 */
    if(value<0) { oslab_judge_text("-"); oslab_judge_u64(UINT64_C(0)-(uint64_t)value); }
    else oslab_judge_u64((uint64_t)value);
    oslab_judge_text("\n");
}
_Noreturn void oslab_judge_shutdown(void) {
    /* UART窗口末尾直接SRST；不得发送结束日志或等待辅助TX排空。 */
    __asm__ volatile("fence iorw,iorw" ::: "memory");
    (void)oslab_sbi_system_reset(0,0);
    for(;;) __asm__ volatile("wfi");
}
