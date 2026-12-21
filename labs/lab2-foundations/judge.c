#include "../support/judge/protocol.h"
void oslab_judge_lab_2_group_practice_testcase(void);
void oslab_judge_lab_2_group_platform_testcase(void);
void oslab_judge_lab_2_testcase(void) {
    oslab_judge_text("[实验二] 先检查函数调用和内核堆，再核对平台地址。\n");
    oslab_judge_lab_2_group_practice_testcase();
    oslab_judge_lab_2_group_platform_testcase();
    oslab_judge_text("[实验二] 11 项自检结束，返回调用者。\n");
}
