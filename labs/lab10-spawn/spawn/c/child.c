#include "oslab/app.h"
#include <stdint.h>
#include <stddef.h>

volatile uint64_t spawn_child_data_anchor = 1;

/* 直接数实际字符串，连同程序名和每一项的结尾零共 4096 字节。 */
static int check_limits(char **argv) {
  if (!argv || !argv[0] || argv[32] || oslab_strcmp(argv[0], "spawn-c-child"))
    return 1;
  size_t total = oslab_strlen(argv[0]) + 1;
  for (unsigned i = 1; i < 32; ++i) {
    if (!argv[i])
      return 2;
    size_t n = oslab_strlen(argv[i]);
    if ((i <= 15 && n != 255) || (i > 16 && n))
      return 3;
    if (i <= 16 && (n < 3 || oslab_memcmp(argv[i], "中", 3)))
      return 4;
    for (size_t j = 3; j < n; ++j)
      if (argv[i][j] != 'x')
        return 4;
    total += n + 1;
  }
  return total == 4096 ? 32 : 5;
}

int main(int argc, char **argv) {
  if (argc == 32)
    return check_limits(argv);
  /* 返回 1 表示指针表有误，2 表示字符串不符。 */
  if (argc != 4 || spawn_child_data_anchor != 1 || argv == 0 || argv[0] == 0 || argv[1] == 0 ||
      argv[2] == 0 || argv[3] == 0 || argv[4] != 0)
    return 1;
  if (oslab_strcmp(argv[0], "spawn-c-child") != 0 || oslab_strcmp(argv[1], "alpha") != 0 ||
      oslab_strcmp(argv[2], "two words") != 0 || argv[3][0] != 0)
    return 2;
  static const char log[] = "[实验十/C 子任务] 收到 alpha、two words 和空串，返回 23\n";
  (void)oslab_sys_write(1, log, sizeof log - 1);
  return 23;
}
