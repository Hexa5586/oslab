/* 先查普通页池。用户空间一旦开始用页，就不能再假定 40925 页都空闲。 */
#include "judge.h"
#include "protocol.h"

void oslab_judge_lab_4_testcase(void) {
  oslab_judge_text("[实验四] 将依次检查普通页、地址空间和用户程序传入的指针。\n");
  oslab_judge_lab_4_group_physical_pages_testcase();
  oslab_judge_lab_4_group_sv39_testcase();
  oslab_judge_lab_4_group_sv39_abi_testcase();
}
