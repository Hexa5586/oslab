/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "oslab/spawn.h"
#include "app_internal.h"

int64_t oslab_sys_spawn(const char *program_name, uint64_t name_length,
                        const struct oslab_spawn_arg *arguments,
                        uint64_t argc, uint64_t completion_queue_id) {
  return oslab_app_invoke(OSLAB_SYS_SPAWN,
                          (uint64_t)(uintptr_t)program_name, name_length,
                          (uint64_t)(uintptr_t)arguments, argc,
                          completion_queue_id);
}
