/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "oslab/syscall.h"

static volatile uint64_t progress = 1;
static const char terminal_marker[] = "SOAK child terminal\n";

int main(int argc, char **argv) {
  if (argc != 2 || argv == 0 || argv[1] == 0 || argv[1][0] < '0' ||
      argv[1][0] > '7' || argv[1][1] != 0)
    return 110;
  int32_t status = argv[1][0] - '0';
  for (unsigned i = 0; i < 32; ++i) {
    progress += i + 1;
    (void)oslab_sys_yield();
  }
  if (oslab_sys_write(1, terminal_marker, sizeof(terminal_marker) - 1) !=
      (int64_t)(sizeof(terminal_marker) - 1)) return 111;
  return status;
}
