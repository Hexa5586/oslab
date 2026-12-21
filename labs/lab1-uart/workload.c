/* UART真实功能检查。各测试用例均返回；发送窗口内只调用学生put/flush。 */
#include <stdint.h>
#include "workload.h"
#include "../support/judge/protocol.h"
static void begin(const char *id,const char *name,const char *step) {
    oslab_judge_case_begin(1,"uart",id,name,"default","main");
    oslab_judge_text("[实验一] ");oslab_judge_text(step);oslab_judge_text("\n");
}
static void send(const uint8_t *p,uint64_t n) {
    for(uint64_t i=0;i<n;++i)oslab_uart_put(p[i]);
}
static void transmit(const uint8_t *p,uint64_t n) {
    if (!oslab_judge_require_uart(OSLAB_JUDGE_UART_PUT | OSLAB_JUDGE_UART_FLUSH))
        return;
    /* 原始窗口检查学生put产生的完整字节，flush正常返回后结束窗口。
     * 后续辅助TX不能独立证明flush物理排空；本测试用例结束后继续普通运行。 */
    oslab_judge_output_begin();send(p,n);oslab_uart_flush();oslab_judge_output_end();oslab_judge_case_end();
}
void oslab_judge_lab_1_case_uart_tx_single_testcase(void) {
    static const uint8_t bytes[]="A";
    begin("uart.tx.single",0,"发送一个A，学生flush返回后结束观察并返回。");
    transmit(bytes,sizeof bytes-1);
}
void oslab_judge_lab_1_case_uart_tx_ordered_testcase(void) {
    static const uint8_t bytes[]="UART ordered text: abc XYZ 0123456789\n";
    begin("uart.tx.ordered",0,"依次发送字母、数字和换行；比较实际完整字节序列。");
    transmit(bytes,sizeof bytes-1);
}
void oslab_judge_lab_1_case_uart_tx_long_testcase(void) {
    static const uint8_t line[]="UART flush line: abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789\n";
    /* 预期负载属于课程自身静态空间，不使用学生堆或UART构造预期值。 */
    static uint8_t bytes[128*(sizeof line-1)];
    begin("uart.tx.long",0,"发送128行长文本，检查顺序、长度与flush正常返回。");
    for(unsigned row=0;row<128;++row)
        for(unsigned col=0;col<sizeof line-1;++col)bytes[row*(sizeof line-1)+col]=line[col];
    transmit(bytes,sizeof bytes);
}
void oslab_judge_lab_1_case_uart_rx_empty_testcase(void) {
    static const char *ids[]={"empty.0","empty.1","empty.2","empty.3","empty.4","empty.5","empty.6","empty.7"};
    begin("uart.rx.empty",0,"连续八次try_get；采样之间保持辅助输出静默，预期均为-1。");
    if (!oslab_judge_require_uart(OSLAB_JUDGE_UART_GET)) return;
    int32_t values[8];
    for(unsigned i=0;i<8;++i)values[i]=oslab_uart_try_get();
    for(unsigned i=0;i<8;++i)oslab_judge_check_i64(ids[i],"无输入轮询返回值",-1,values[i]);
    oslab_judge_case_end();
}
static void receive(uint8_t expected,const char *id,const char *after_id) {
    /* 两种启动命令共同识别公开输入请求；每次一个字节，不假设RX FIFO容量。
     * 只通过学生try_get取字节；没有私有串口读取实现或GDB注入。 */
    oslab_judge_input_uart(&expected,1);
    int32_t value;
    do {value=oslab_uart_try_get();} while(value==-1);
    int32_t after=oslab_uart_try_get();
    oslab_judge_check_i64(id,"本次接收的字节值",expected,value);
    oslab_judge_check_i64(after_id,"字节消费后立即空轮询",-1,after);
}
void oslab_judge_lab_1_case_uart_rx_once_testcase(void) {
    begin("uart.rx.once",0,"请求字符R，检查收到82且只消费一次。");
    if (!oslab_judge_require_uart(OSLAB_JUDGE_UART_GET)) return;
    receive('R',"receive.value","receive.empty");oslab_judge_case_end();
}
void oslab_judge_lab_1_case_uart_rx_ordered_testcase(void) {
    static const uint8_t bytes[]="UART";
    static const char *ids[]={"receive.0","receive.1","receive.2","receive.3"};
    static const char *empty[]={"empty.0","empty.1","empty.2","empty.3"};
    begin("uart.rx.ordered",0,"依次请求U、A、R、T；每步消费后再次确认没有重复字节。");
    if (!oslab_judge_require_uart(OSLAB_JUDGE_UART_GET)) return;
    for(unsigned i=0;i<4;++i)receive(bytes[i],ids[i],empty[i]);
    oslab_judge_case_end();
}
void oslab_judge_lab_1_group_uart_testcase(void) {
    oslab_judge_lab_1_case_uart_tx_single_testcase();
    oslab_judge_lab_1_case_uart_tx_ordered_testcase();
    oslab_judge_lab_1_case_uart_tx_long_testcase();
    oslab_judge_lab_1_case_uart_rx_empty_testcase();
    oslab_judge_lab_1_case_uart_rx_once_testcase();
    oslab_judge_lab_1_case_uart_rx_ordered_testcase();
}
/* 实验入口依次检查全部六项UART行为，然后返回。 */
void oslab_judge_lab_1_testcase(void){oslab_judge_lab_1_group_uart_testcase();}
