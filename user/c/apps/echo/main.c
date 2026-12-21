/* SPDX-License-Identifier: MIT */
#include "oslab/output.h"

int main(int argc, char **argv) {
  /* argv[0] 是命令名，shell 已经把后面的词分开了。 */
  for (int i = 1; i < argc; ++i) {
    if (i > 1 && !oslab_write_text(" ")) return 1;
    if (!oslab_write_text(argv[i])) return 1;
  }
  return oslab_write_text("\n") ? 0 : 1;
}
