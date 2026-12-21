#ifndef OSLAB_PLATFORM_PRACTICE_H
#define OSLAB_PLATFORM_PRACTICE_H
#include <stdint.h>
/* 10个数值字段按指导书次序排列；日期、时钟、漂移参数保留原字符串。 */
struct oslab_platform_snapshot {
    uint64_t values[10];
    char strings[3][24];
};
/* 采集函数只向课程调用者的局部变量写入本地声明值。 */
void oslab_platform_practice_c_snapshot(struct oslab_platform_snapshot *out);
void oslab_platform_practice_rust_snapshot(struct oslab_platform_snapshot *out);
/* 所有练习入口正常返回，不依赖GDB、选择区或关机。 */
void oslab_judge_lab_2_testcase(void);
void oslab_judge_lab_2_group_platform_testcase(void);
void oslab_judge_lab_2_case_platform_constants_testcase(void);
void oslab_judge_lab_2_case_platform_boundaries_testcase(void);
void oslab_judge_lab_2_case_platform_reservations_testcase(void);
#endif
