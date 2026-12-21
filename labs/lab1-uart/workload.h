/* 课程UART入口：三个RX测试用例和三个TX测试用例均在检查、清理后返回。 */
#ifndef OSLAB_UART_WORKLOAD_H
#define OSLAB_UART_WORKLOAD_H
#include <stdint.h>
void oslab_uart_put(uint8_t);
int32_t oslab_uart_try_get(void);
void oslab_uart_flush(void);
void oslab_judge_lab_1_testcase(void);
void oslab_judge_lab_1_group_uart_testcase(void);
void oslab_judge_lab_1_case_uart_tx_single_testcase(void);
void oslab_judge_lab_1_case_uart_tx_ordered_testcase(void);
void oslab_judge_lab_1_case_uart_tx_long_testcase(void);
void oslab_judge_lab_1_case_uart_rx_empty_testcase(void);
void oslab_judge_lab_1_case_uart_rx_once_testcase(void);
void oslab_judge_lab_1_case_uart_rx_ordered_testcase(void);
#endif
