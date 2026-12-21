/* 文件系统实验只调用MiniFS与Rust文件封装的公开检查。 */
#include "../support/judge/protocol.h"
void oslab_judge_lab_9_group_mount_testcase(void);
void oslab_judge_lab_9_group_minifs_testcase(void);
void oslab_judge_lab_9_group_minifs_interop_testcase(void);
void oslab_judge_lab_9_testcase(void) {
    oslab_judge_text("[实验九] 先挂载和换根，再让 C 和 Rust 用户程序读写文件。\n");
    oslab_judge_lab_9_group_mount_testcase();
    oslab_judge_lab_9_group_minifs_testcase();
    oslab_judge_lab_9_group_minifs_interop_testcase();
    oslab_judge_text("[实验九] 文件系统测试结束。\n");
}
