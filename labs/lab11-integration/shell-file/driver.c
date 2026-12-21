/* 文件用例运行原版 shell。只在看见当前步骤的提示后才输入下一串按键。 */
#include "../common/shell-session.h"
#include "scenario.h"

static void scenario(unsigned index) {
  static const char *const prompts[] = {
      "[编辑器] 保存后用 cat 读回，再删除并重建文件。\n",
      "[编辑器] 移动、滚动、保存和放弃修改，检查空文件和制表符。\n",
      "[编辑器] 还剩一个字节。依次输入 B 和 C，只有 B 能写入。\n"};
  const struct scenario *scene = &scenarios[index];
  struct shell_session session = {0};
  oslab_judge_case_begin(11, "shell-file", "shell.file-roundtrip", 0, scene->name, "main");
  oslab_judge_text(prompts[index]);
  if (start_shell(&session, "lab11-integration/shell-file/inputs/ramdisk.img", IMAGE_BYTES,
                  0)) {
    for (unsigned i = 0; i < scene->count; i++) {
      const struct step *step = &scene->steps[i];
      oslab_judge_input_uart_after(step->marker, step->marker_bytes, step->input,
                                   step->input_bytes);
    }
    oslab_judge_observe_begin("shell-file", scene->name);
    int32_t ran = oslab_task_run();
    oslab_judge_output_end();
    check("shell.run", ran);
  }
  finish_shell(&session);
}

void oslab_judge_lab_11_case_shell_file_roundtrip_testcase(void) {
  for (unsigned i = 0; i < 3; i++)
    scenario(i);
}
void oslab_judge_lab_11_group_shell_file_testcase(void) {
  oslab_judge_lab_11_case_shell_file_roundtrip_testcase();
}
