/* SPDX-License-Identifier: MIT */
#include "oslab/output.h"

/* shell 把命令名放在 argv[0]。从 argv[1] 起才是我们输入的参数。 */
int main(int argc, char **argv) {
    const char *name = argc > 1 ? argv[1] : "world";
    if (!oslab_write_text("Hello, ") || !oslab_write_text(name) ||
        !oslab_write_text("!\n")) return 1;
    return 0;
}
