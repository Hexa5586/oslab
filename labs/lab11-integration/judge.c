/* 保持同一次开机，最后一组反复启动 2048 个子任务。 */
#include "../support/judge/protocol.h"
extern void oslab_judge_lab_11_group_concurrency_testcase(void);
extern void oslab_judge_lab_11_group_lifecycle_testcase(void);
extern void oslab_judge_lab_11_group_shell_file_testcase(void);
extern void oslab_judge_lab_11_group_shell_recovery_testcase(void);
extern void oslab_judge_lab_11_group_soak_testcase(void);

void oslab_judge_lab_11_testcase(void) {
  oslab_judge_text("[实验十一] 并发与回收、文件操作、出错后再试、长时间运行，共 16 项。\n");
  oslab_judge_lab_11_group_concurrency_testcase();
  oslab_judge_lab_11_group_lifecycle_testcase();
  oslab_judge_lab_11_group_shell_file_testcase();
  oslab_judge_lab_11_group_shell_recovery_testcase();
  oslab_judge_lab_11_group_soak_testcase();
}
