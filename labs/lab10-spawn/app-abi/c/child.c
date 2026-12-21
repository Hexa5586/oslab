#include "oslab/app.h"
#include <stdint.h>

extern void app_abi_anchor(void);

int main(int argc, char **argv) {
  static const char expected_name[] = "app-abi-c-child";
  app_abi_anchor();
  if (argc != 3 || argv == 0 || argv[0] == 0 || argv[1] == 0 || argv[2] == 0 || argv[3] != 0)
    return 1;
  if (oslab_strcmp(argv[0], expected_name) != 0 || oslab_strcmp(argv[1], "alpha") != 0 ||
      oslab_strcmp(argv[2], "two words") != 0)
    return 2;
  static const char log[] = "[实验十/C子任务] 收到程序名、alpha 和 two words，返回 37。\n";
  if (oslab_sys_write(1, log, sizeof(log) - 1) != sizeof(log) - 1)
    return 3;
  return 37;
}
