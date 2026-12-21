/* 当前实验只运行所属用例；角色实现与正常消息准备代码由课程共享。 */
#define MQ_LAB 8
#define MQ_GROUP "message-queue"
#define MQ_INPUT_PREFIX "lab8-message-queue/inputs"
#include "../support/mq-test/driver.h"
#define OSLAB_MQ_ENTRY(index, slug) \
  void oslab_judge_lab_8_case_##slug##_c_testcase(void) { run_queue(index, 0); } \
  void oslab_judge_lab_8_case_##slug##_rust_testcase(void) { run_queue(index, 1); } \
  void oslab_judge_lab_8_case_##slug##_testcase(void) { run_queue(index, 0); run_queue(index, 1); }
OSLAB_MQ_ENTRY(1, mq_fifo)
OSLAB_MQ_ENTRY(2, mq_capacity)
OSLAB_MQ_ENTRY(3, mq_competing_receivers)
OSLAB_MQ_ENTRY(4, mq_bad_pointer)
OSLAB_MQ_ENTRY(5, mq_delete_waiters)
OSLAB_MQ_ENTRY(6, mq_owner_exit)
#undef OSLAB_MQ_ENTRY
void oslab_judge_lab_8_group_message_queue_c_testcase(void) {
  for (unsigned index = 1; index <= 6; ++index) {
    run_queue(index, 0);
  }
}
void oslab_judge_lab_8_group_message_queue_rust_testcase(void) {
  for (unsigned index = 1; index <= 6; ++index) {
    run_queue(index, 1);
  }
}
void oslab_judge_lab_8_group_message_queue_testcase(void) {
  for (unsigned index = 1; index <= 6; ++index) {
    run_queue(index, 0);
    run_queue(index, 1);
  }
}
void oslab_judge_lab_8_testcase(void) { oslab_judge_lab_8_group_message_queue_testcase(); }
