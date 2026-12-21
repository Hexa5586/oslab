/* 公开课程输出库。学生调用课程入口，编码与断言由课程源码负责。
 * 宿主只读取实际输出，不向内核注入选择结构或控制函数返回。 */
#ifndef OSLAB_JUDGE_PROTOCOL_H
#define OSLAB_JUDGE_PROTOCOL_H
#include <stdint.h>
#include "catalog-platform.h"
/* 原生check引用唯一目录中的冻结期望与中文说明。动态资源基线仍实测。 */
int64_t oslab_judge_expected(const char *check_id);
const char *oslab_judge_label(const char *check_id);
/* 单一目录中的固定逐次预期展开为独立普通check，完整公开每轮实际值。 */
int oslab_judge_sample_i64(const char *check_id, int64_t actual);
/* 一次普通测试用例从begin到end串行执行。attempt在本次内核启动中自动递增。
 * 必要check集合与预期登记在labs/catalog.toml，宿主不能仅凭孤立PASS判断通过。 */
void oslab_judge_case_begin(unsigned lab, const char *group,
    const char *case_id, const char *name,
    const char *variant, const char *phase);
int oslab_judge_check_i64(const char *check_id, const char *label,
    int64_t expected, int64_t actual);
int oslab_judge_check_u64(const char *check_id, const char *label,
    uint64_t expected, uint64_t actual);
int oslab_judge_check_text(const char *check_id, const char *label,
    const char *expected, const char *actual);
void oslab_judge_case_end(void);
void oslab_judge_case_incomplete(const char *status, const char *detail);
/* 只识别课程自己的未实现弱桩，不探测设备、不发送或读取字节。
 * 先在精确窗口外检查，避免把“尚未实现”误报成输出内容错误。 */
enum { OSLAB_JUDGE_UART_PUT = 1, OSLAB_JUDGE_UART_GET = 2,
       OSLAB_JUDGE_UART_FLUSH = 4 };
int oslab_judge_require_uart(unsigned functions);
/* 外部UART刺激由run/judge共同运行层处理，与显示过滤或评判器无关。 */
void oslab_judge_input_uart(const uint8_t *bytes, uint64_t length);
/* 预登记顺序刺激：只有普通真实输出出现marker后才发送，输出窗口内也生效。
 * matcher只消费已登记队列，不把窗口里的payload重新解析成课程协议。 */
void oslab_judge_input_uart_after(const uint8_t *marker, uint64_t marker_length,
                                 const uint8_t *bytes, uint64_t length);
/* terminal窗口描述之后本输出库永久静默。真实put/flush/SRST由课程测试用例调用，
 * 本函数不替学生发送、排空或关机，不能在其后调用另一个测试用例。 */
void oslab_judge_uart_window(const uint8_t *expected, uint64_t length);
/* 非终止输出窗口：两边界之间仅运行学生的真实输出路径，不打辅助日志。
 * end后可继续case；宿主比较全部实际字节，生成output.bytes.1等必需check。
 * 这里只验内容与调用返回，不能独立证明flush返回瞬间的物理排空。 */
void oslab_judge_output_begin(void);
void oslab_judge_output_end(void);
/* 普通应用的UART观察窗口。公开oracle只读本段真实输出与输入记录；
 * 调用方预登记输入后运行任务，结束用同一个output_end，窗口不发送控制请求。 */
void oslab_judge_observe_begin(const char *oracle, const char *variant);
/* 图形是公共运行刺激：截图后固定收到UART C，按键批次后固定收到K。
 * 课程调用者通过普通UART读取确认；确认不含像素判定，也不代替input_read。
 * pattern公开值：solid-blue/solid-red/checkerboard-8/purple/edge-border。
 * 截图精确匹配整个指定宽高，不裁剪或忽略其他像素。 */
void oslab_judge_capture(const char *pattern, uint32_t width, uint32_t height);
void oslab_judge_input_key(uint32_t code, uint32_t down, uint32_t pairs);
void oslab_judge_text(const char *text);
void oslab_judge_u64(uint64_t value);
void oslab_judge_fact(const char *field, uint64_t value);
/* 有符号返回值按原符号显示，避免把-1打印成巨大的无符号整数。 */
void oslab_judge_signed_fact(const char *field, int64_t value);
_Noreturn void oslab_judge_shutdown(void);
/* 维护侧obj仅实现此单字节TX符号。格式、断言与协议全部在公开源码。 */
void oslab_judge_aux_uart_put(uint8_t byte);
#endif
