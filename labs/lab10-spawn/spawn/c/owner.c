#include "oslab/app.h"
#include <stdint.h>

/* Spawned on the cycle's main queue with the spare queue ID in argv[1].
 * This probes that a child cannot use a queue it does not own for spawn. */
volatile uint64_t spawn_owner_anchor = 1;

int main(int argc, char **argv) {
  uint64_t queue = 0;
  /* The queue ID crosses the spawn boundary as one decimal argv string. */
  /* Returns 1/2 identify malformed launch data or an invalid numeric ID. */
  if (argc != 2 || argv == 0 || argv[1] == 0 || argv[1][0] == 0 || spawn_owner_anchor != 1)
    return 1;
  for (const char *cursor = argv[1]; *cursor != 0; ++cursor) {
    if (*cursor < '0' || *cursor > '9' || queue > (UINT64_MAX - 9) / 10)
      return 2;
    queue = queue * 10 + (uint64_t)(*cursor - '0');
  }
  /* 主队列和备用队列都属于父任务。子任务能读到队列号，却不能拿它启动程序。 */
  /* Return 3 means the foreign-queue spawn was not rejected with EPERM. */
  if (queue == 0 || oslab_sys_spawn("spawn-c-child", sizeof("spawn-c-child") - 1, 0, 1,
                                    queue) != -OSLAB_EPERM)
    return 3;
  (void)oslab_sys_write(1, "[实验十/C子任务] 用父任务的队列启动，返回 -1\n",
                        sizeof("[实验十/C子任务] 用父任务的队列启动，返回 -1\n") - 1);
  return 0;
}
