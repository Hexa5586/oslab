/* SPDX-License-Identifier: MIT */
#include "oslab/app.h"

/* myapp Hi 把 Hi 原样写入新文件 notes。返回 2 表示用法有误，1 表示操作失败。 */
int main(int argc, char **argv) {
    // argv[0] 是程序名。先检查项数，再取要保存的那个词。
    if (argc != 2) {
        oslab_write_text("usage: myapp WORD\n");
        return 2;
    }
    const char *word = argv[1];

    // 创建失败就停下，否则下一步可能会覆盖别人写的 notes。
    int64_t rc = oslab_sys_file_create("notes", 5);
    if (rc != 0) {
        oslab_write_text(rc == -OSLAB_EEXIST ? "notes exists\n"
                                             : "create failed\n");
        return 1;
    }
    // 只保存正文。结尾的零和提示消息里的换行都不写进文件。
    rc = oslab_sys_file_write("notes", 5, word, oslab_strlen(word));
    if (rc != 0) {
        oslab_write_text("write failed\n");
        return 1;
    }
    return oslab_write_text("saved notes\n") ? 0 : 1;
}
