/* SPDX-License-Identifier: MIT */
/* 每项都有独立的目录、用户地址空间和回收步骤。三种选做调用互不依赖。 */
#include "../../support/course-resources/course-resources.h"
#include "../../support/judge/protocol.h"
#include "result.h"
#include <oslab/core-services.h>
#include <oslab/framework.h>
#include <oslab/memory.h>

extern const char *oslab_judge_core_services_block_reason(void);
extern void oslab_judge_core_services_stop(const char *reason);

#define INPUTS "lab9-minifs/extensions/inputs/"
struct facts {
  unsigned count;
  const char *keys[12];
};
struct extension_case {
  const char *id, *name;
  struct facts user, detached;
};
#include "cases.h"

static int same(const char *a, const char *b) {
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}

static void check(const char *key, int64_t value) {
  oslab_judge_check_i64(key, oslab_judge_label(key), oslab_judge_expected(key),
                        value);
}

/* argv[0] 是这次要做的操作名。任务退出后、join 之前，数据页仍由它持有。 */
static bool run_task(const uint8_t *elf, const char *operation,
                     const struct facts *facts) {
  struct oslab_argument arg = {(const uint8_t *)operation, 0};
  while (operation[arg.length])
    ++arg.length;
  uint64_t task = 0;
  int32_t rc = oslab_task_create_args(elf, ELF_BYTES, 1, &arg, &task);
  oslab_judge_signed_fact("task_create_return", rc);
  if (rc != 0)
    return false;
  if (!task) {
    oslab_judge_core_services_stop("创建成功却没有可回收的任务号。");
    return false;
  }

  struct extension_result result = {0};
  void *space = NULL;
  rc = oslab_task_run();
  if (!rc)
    rc = oslab_task_address_space(task, &space);
  int64_t copied =
      (!rc && space)
          ? oslab_space_copy_in(space, &result, RESULT_ADDRESS, sizeof result)
          : -1;
  oslab_judge_signed_fact("result_copy", copied);
  int32_t status = -1;
  uint32_t reason = 0;
  int32_t joined = oslab_task_join(task, &status, &reason);
  oslab_judge_signed_fact("task_join_return", joined);
  oslab_judge_signed_fact("task_exit_status", status);
  oslab_judge_fact("task_exit_reason", reason);
  if (joined)
    oslab_judge_core_services_stop("选做文件操作中的任务没有回收。");
  if (copied != (int64_t)sizeof result || result.count != facts->count)
    return false;
  for (unsigned i = 0; i < facts->count; ++i)
    check(facts->keys[i], result.values[i]);
  return !joined && reason == 1 && status == 0;
}

static void run_case(unsigned index) {
  const struct extension_case *row = &cases[index];
  oslab_judge_case_begin(9, "extensions", row->id, row->name, "default",
                         "main");
  const char *blocked = oslab_judge_core_services_block_reason();
  if (blocked) {
    oslab_judge_case_incomplete("PREREQUISITE", blocked);
    return;
  }

  const char *fixture =
      same(row->id, "dir.empty") ? INPUTS "empty.img" : INPUTS "sparse.img";
  uint8_t *image = oslab_heap_alloc(IMAGE_BYTES, 16);
  uint8_t *expected = oslab_heap_alloc(IMAGE_BYTES, 16);
  uint8_t *elf = oslab_heap_alloc(ELF_BYTES, 16);
  bool borrowed = false;
  if (!image || !expected || !elf ||
      oslab_course_input_copy(fixture, image, IMAGE_BYTES) != IMAGE_BYTES ||
      oslab_course_input_copy(INPUTS "extensions.elf", elf, ELF_BYTES) !=
          ELF_BYTES) {
    oslab_judge_case_incomplete("INVALID",
                                "无法准备 MiniFS 选做镜像或用户程序。");
    goto cleanup;
  }

  /* 可见变化只允许发生在第 0 号文件项的名称和长度字段。整份镜像逐字节比较。 */
  memcpy(expected, image, IMAGE_BYTES);
  if (same(row->id, "rename.in-place")) {
    uint8_t *entry = expected + 64;
    entry[1] = 1;
    memset(entry + 8, 0, 48);
    entry[8] = 'x';
  }
  int32_t mounted = oslab_minifs_mount(image, IMAGE_BYTES);
  check("image.mount", mounted);
  if (mounted != 0) {
    oslab_judge_case_incomplete(mounted == -38 ? "UNIMPLEMENTED" : "FAIL",
                                "选做镜像未能挂载。");
    goto cleanup;
  }
  borrowed = true;
  bool ready = run_task(elf, row->id, &row->user);
  check("task.finished", ready);
  int32_t unmounted = oslab_minifs_unmount();
  check("cleanup.unmount", unmounted);
  if (unmounted) {
    oslab_judge_core_services_stop(
        "卸载未成功，保留内核仍可能使用的选做镜像。");
    oslab_judge_case_incomplete("FAIL", "选做镜像仍在使用。");
    goto cleanup;
  }
  borrowed = false;
  check("image.exact", memcmp(image, expected, IMAGE_BYTES) == 0);
  if (ready && row->detached.count) {
    const char *op = same(row->id, "dir.empty")     ? "dir.unmounted"
                     : same(row->id, "stat.errors") ? "stat.unmounted"
                                                    : "rename.unmounted";
    ready = run_task(elf, op, &row->detached);
    check("detached.finished", ready);
  }
  if (ready)
    oslab_judge_case_end();
  else
    oslab_judge_case_incomplete("FAIL",
                                "未能正常回收任务并取得完整的调用结果。");

cleanup:
  oslab_heap_free(elf);
  oslab_heap_free(expected);
  if (!borrowed)
    oslab_heap_free(image);
}

void oslab_judge_lab_9_group_extensions_testcase(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i)
    run_case(i);
}

#define ENTRY(index, name)                                                     \
  void name(void) { run_case(index); }
EXTENSION_ENTRIES(ENTRY)
#undef ENTRY
