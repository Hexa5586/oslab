/* shell 只在实验十一的三个用例组中把系统调用结果写到用户数据页。 */
#ifndef COURSE_SHELL_CHECKS_H
#define COURSE_SHELL_CHECKS_H
#include "shell-result.h"
#include <oslab/core-services.h>
#include <oslab/framework.h>

static inline int shell_started(const struct shell_event *e, const char *name) {
  if (e->kind != 1 || e->name_length > sizeof e->name)
    return 0;
  unsigned i = 0;
  while (i < e->name_length && name[i] && e->name[i] == name[i])
    i++;
  return i == e->name_length && !name[i];
}

static inline int shell_received(const struct shell_event *e, uint64_t child, int32_t status,
                                 uint32_t reason) {
  struct oslab_mq_record record;
  _Static_assert(sizeof record == sizeof e->message, "shell completion size");
  memcpy(&record, e->message, sizeof record);
  if (e->kind != 2 || e->returned || record.kind != 2 || record.payload_length ||
      record.source_task_id != child || record.completion_status != status ||
      record.completion_reason != reason || record.reserved_zero)
    return 0;
  for (unsigned i = 0; i < sizeof record.payload; i++)
    if (record.payload[i])
      return 0;
  return 1;
}
#endif
