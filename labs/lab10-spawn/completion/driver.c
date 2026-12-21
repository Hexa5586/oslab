/* 当前实验只运行所属用例；角色实现与正常消息准备代码由课程共享。 */
#define MQ_LAB 10
#define MQ_GROUP "completion"
#define MQ_INPUT_PREFIX "lab10-spawn/completion/inputs"
#include "../../support/mq-test/driver.h"
#define OSLAB_MQ_ENTRY(index, slug) \
  void oslab_judge_lab_10_case_##slug##_c_testcase(void) { run_queue(index, 0); } \
  void oslab_judge_lab_10_case_##slug##_rust_testcase(void) { run_queue(index, 1); } \
  void oslab_judge_lab_10_case_##slug##_testcase(void) { run_queue(index, 0); run_queue(index, 1); }
OSLAB_MQ_ENTRY(7, mq_completion_reservation)
OSLAB_MQ_ENTRY(8, mq_completion_cancel)
#undef OSLAB_MQ_ENTRY
void oslab_judge_lab_10_group_completion_c_testcase(void) {
  for (unsigned index = 7; index <= 8; ++index) {
    run_queue(index, 0);
  }
}
void oslab_judge_lab_10_group_completion_rust_testcase(void) {
  for (unsigned index = 7; index <= 8; ++index) {
    run_queue(index, 1);
  }
}
void oslab_judge_lab_10_group_completion_testcase(void) {
  for (unsigned index = 7; index <= 8; ++index) {
    run_queue(index, 0);
    run_queue(index, 1);
  }
}
