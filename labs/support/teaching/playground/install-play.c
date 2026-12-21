/* SPDX-License-Identifier: MIT */
/* play 是普通 MiniFS 文件。只有主动运行本安装程序，才使用一个空槽。 */
#include "console.h"
#include "oslab/file.h"
#include "oslab_abi.h"

extern const uint8_t play_image[], play_image_end[];

int main(void) {
    static const char name[] = "play";
    int64_t rc = oslab_sys_file_create(name, sizeof name - 1);
    if (rc == -OSLAB_EEXIST) {
        print("[游乐场] play 已存在，保留原文件。\n");
        return 0;
    }
    if (rc != 0) {
        print("[游乐场] 创建 play 失败，请确认 MiniFS 已挂载并预留一个普通空槽。\n");
        return 1;
    }
    size_t length = (uintptr_t)play_image_end - (uintptr_t)play_image;
    if (oslab_sys_file_write(name, sizeof name - 1, play_image, length) != 0) {
        (void)oslab_sys_file_delete(name, sizeof name - 1);
        print("[游乐场] 写入 play 失败。\n");
        return 1;
    }
    print("[游乐场] 已装入 play。在 shell 输入 play 查看玩法。\n");
    return 0;
}
