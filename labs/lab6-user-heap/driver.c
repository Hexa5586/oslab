/* 在 yield 或退出后读用户程序留下的结果。任务仍持有地址空间，直到 join。 */
#include <oslab/memory.h>
#include "../lab5-elf/course-elf.h"
#include "cases.h"
extern int32_t oslab_elf_course_recycle_rust(uint64_t target, uint64_t *out);
static uint64_t result[32];
static int read_result(void *space) {
  int64_t rc =
      oslab_space_copy_in(space, result, UINT64_C(0x12000), sizeof result);
  if (rc != (int64_t)sizeof result) {
    oslab_judge_signed_fact("result_copy", rc);
    return 0;
  }
  return 1;
}
static void check_value(const char *id, int64_t actual) {
  oslab_judge_check_i64(id, oslab_judge_label(id), oslab_judge_expected(id), actual);
}

static void user_values(const struct brk_case *row) {
  for (unsigned i = 0; i < row->count; ++i)
    check_value(row->facts[i], (int64_t)result[i]);
}

/* 从上限往下只留两页给堆。这样能试到合法的上限地址，无须分配数百 GiB。 */
static int check_limit(void) {
  const uint64_t guard = UINT64_C(0x3ffffdf000);
  const uint64_t base = guard - 8192;
  const uint64_t busy = guard - 4096;
  void *space = 0;
  int rc = oslab_space_create(&space);
  check_value("limit.space", rc);
  if (rc || !space) return 0;

  int ready = 0;
  check_value("limit.before", (int64_t)oslab_space_brk(space, 0));
  check_value("limit.align", oslab_space_brk_init(space, base + 1));
  rc = oslab_space_brk_init(space, base);
  check_value("limit.init", rc);
  if (rc) goto done;

  /* 第二页已有数据，增长应当失败，第一页也不应留下映射。 */
  rc = oslab_space_map_zeroed_range(space, busy, 1, 11);
  check_value("limit.occupied", rc);
  if (rc) goto done;
  uint8_t tag = 0x5a, found = 0;
  check_value("limit.write", oslab_space_copy_out(space, busy, &tag, 1));
  check_value("limit.conflict", (int64_t)oslab_space_brk(space, guard));
  struct oslab_mapping map = {0};
  check_value("limit.absent", oslab_space_lookup(space, base, &map));
  check_value("limit.preserved",
              oslab_space_copy_in(space, &found, busy, 1) == 1 && found == tag);

  /* 腾出第二页，再次请求相同的堆尾，最后一个有效字节是 guard - 1。 */
  uint64_t pa = 0;
  rc = oslab_space_unmap(space, busy, &pa);
  check_value("limit.unmap", rc);
  if (rc) goto done;
  rc = oslab_page_free(pa);
  check_value("limit.free", rc);
  if (rc) goto done;
  check_value("limit.reached", (int64_t)oslab_space_brk(space, guard));
  check_value("limit.last", oslab_space_lookup(space, guard - 1, &map) == 0 &&
                            map.permissions == 11 && map.page_bytes == 4096);
  check_value("limit.guard", oslab_space_lookup(space, guard, &map));
  ready = 1;
done:
  rc = oslab_space_destroy(space);
  check_value("limit.destroy", rc);
  if (rc) oslab_elf_course_stop("检查堆上限后无法销毁临时空间");
  return ready && !rc;
}

/* 调度过程中也可能先遇到时钟中断。读到对应步骤号才能继续下一步。 */
static int reach(void *space, uint64_t stage) {
  oslab_judge_text(
      "[brk] 等用户程序写好结果并让出。\n");
  oslab_judge_fact("目标用户阶段", stage);
  while (1) {
    int rc = oslab_task_run_once();
    if (rc) {
      oslab_judge_signed_fact("stage_run_once", rc);
      return 0;
    }
    if (!read_result(space))
      return 0;
    if (result[30] == stage)
      return 1;
  }
}
static int terminal(uint64_t task, uint32_t expected_reason) {
  int32_t status = -1;
  uint32_t reason = 0;
  int rc = oslab_task_join(task, &status, &reason);
  oslab_judge_signed_fact("join_return", rc);
  oslab_judge_signed_fact("terminal_status", status);
  oslab_judge_fact("terminal_reason", reason);
  if (rc)
    oslab_elf_course_stop("brk任务join失败，借用空间尚未回收");
  return rc == 0 && reason == expected_reason &&
         (expected_reason == 2 || status == 0);
}
static int check_brk_initialization(void) {
  void *space = 0;
  oslab_judge_text(
      "[brk] 先将堆起点设为 0x13000，再试一次 0x14000。\n");
  int rc = oslab_space_create(&space);
  oslab_judge_check_i64("brk.space.create", oslab_judge_label("brk.space.create"), oslab_judge_expected("brk.space.create"), rc);
  if (rc)
    return 0;
  rc = oslab_space_brk_init(space, UINT64_C(0x13000));
  oslab_judge_check_i64("brk.init.first", oslab_judge_label("brk.init.first"), oslab_judge_expected("brk.init.first"), rc);
  int initialized = rc == 0;
  if (initialized) {
    /* 两个初值均合法，只观察重复初始化，不混入无效参数的判错顺序。 */
    rc = oslab_space_brk_init(space, UINT64_C(0x14000));
    oslab_judge_check_i64("brk.init.repeat", oslab_judge_label("brk.init.repeat"), oslab_judge_expected("brk.init.repeat"), rc);
    oslab_judge_check_u64("brk.init.current", oslab_judge_label("brk.init.current"), oslab_judge_expected("brk.init.current"), oslab_space_brk(space, 0));
  }
  /* 销毁这个临时空间，接着运行用户程序。 */
  rc = oslab_space_destroy(space);
  oslab_judge_check_i64("brk.space.destroy", oslab_judge_label("brk.space.destroy"), oslab_judge_expected("brk.space.destroy"), rc);
  if (rc) {
    oslab_elf_course_stop("检查堆初始化后无法销毁临时空间");
    return 0;
  }
  return initialized;
}
static void run_case(unsigned index) {
  const struct brk_case *row = &cases[index];
  oslab_judge_case_begin(6, "brk", row->id, row->name, "default", "main");
  if (oslab_elf_course_blocked()) {
    oslab_judge_case_incomplete("PREREQUISITE", oslab_elf_course_blocked());
    return;
  }
  int rc = oslab_elf_course_warm();
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "PREREQUISITE",
                                "准备页分配或地址空间失败");
    return;
  }
  uint8_t *file = oslab_heap_alloc(COURSE_ELF_MAX, 16);
  uint64_t before = 0, after = 0, task = 0;
  if (!file) {
    oslab_judge_case_incomplete("INVALID", "课程固定堆不足以准备brk ELF");
    return;
  }
  rc = oslab_elf_course_capacity(&before);
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "FAIL",
                                "普通页容量查询失败");
    goto free;
  }
  if (index == 0 && !check_brk_initialization())
    goto end;
  if (index == 1 && !check_limit())
    goto end;
  int64_t bytes = oslab_course_input_copy(row->path, file, COURSE_ELF_MAX);
  if (bytes <= 0) {
    oslab_judge_case_incomplete("INVALID", "找不到用户堆测试程序");
    goto free;
  }
  rc = oslab_task_create(file, (uint64_t)bytes, &task);
  if (rc == -38) {
    oslab_judge_case_incomplete("UNIMPLEMENTED", "尚未实现 ELF 任务接口");
    goto free;
  }
  oslab_judge_check_i64("task.create", oslab_judge_label("task.create"), oslab_judge_expected("task.create"), rc);
  if (rc)
    goto end;
  void *space = 0;
  rc = oslab_task_address_space(task, &space);
  oslab_judge_check_i64("task.space", oslab_judge_label("task.space"), oslab_judge_expected("task.space"), rc);
  if (rc)
    goto cleanup;
  if (index == 3) {
    oslab_judge_text(
        "[brk] 收缩前后各写一次 ABCD。\n");
    oslab_judge_output_begin();
    rc = oslab_task_run();
    oslab_judge_output_end();
    oslab_judge_check_i64("task.run", oslab_judge_label("task.run"), oslab_judge_expected("task.run"), rc);
    if (read_result(space)) user_values(row);
    oslab_judge_check_u64("task.terminal", oslab_judge_label("task.terminal"), oslab_judge_expected("task.terminal"), (uint64_t)terminal(task, 1));
    task = 0;
  } else {
    int reached = reach(space, 1);
    oslab_judge_check_u64("stage.ready", oslab_judge_label("stage.ready"), oslab_judge_expected("stage.ready"), (uint64_t)reached);
    if (!reached)
      goto cleanup;
    if (index == 2) {
      uint64_t available = 0;
      rc = oslab_elf_course_hold(1, &available);
      oslab_judge_check_i64("pressure.prepare", oslab_judge_label("pressure.prepare"), oslab_judge_expected("pressure.prepare"), rc);
      if (rc)
        goto cleanup;
      reached = reach(space, 2);
      oslab_judge_check_u64("stage.oom", oslab_judge_label("stage.oom"), oslab_judge_expected("stage.oom"), (uint64_t)reached);
      struct oslab_mapping mapping = {0};
      oslab_judge_check_i64("rollback.page1", oslab_judge_label("rollback.page1"), oslab_judge_expected("rollback.page1"), oslab_space_lookup(space, UINT64_C(0x14000), &mapping));
      oslab_judge_check_i64("rollback.page2", oslab_judge_label("rollback.page2"), oslab_judge_expected("rollback.page2"), oslab_space_lookup(space, UINT64_C(0x15000), &mapping));
      uint64_t pa = 0;
      rc = oslab_page_alloc(&pa);
      oslab_judge_check_i64("rollback.capacity", oslab_judge_label("rollback.capacity"), oslab_judge_expected("rollback.capacity"), rc);
      if (rc == 0)
        oslab_judge_check_i64("rollback.release", oslab_judge_label("rollback.release"), oslab_judge_expected("rollback.release"), oslab_page_free(pa));
      oslab_judge_check_i64("pressure.release", oslab_judge_label("pressure.release"), oslab_judge_expected("pressure.release"), oslab_elf_course_release());
    }
    user_values(row);
    if (index == 4) {
      struct oslab_mapping old = {0};
      rc = oslab_space_lookup(space, UINT64_C(0x13000), &old);
      oslab_judge_check_i64("heap.lookup", oslab_judge_label("heap.lookup"), oslab_judge_expected("heap.lookup"), rc);
      if (rc)
        goto cleanup;
      static uint8_t page[4096];
      int64_t copied =
          oslab_space_copy_in(space, page, UINT64_C(0x13000), sizeof page);
      int filled = copied == sizeof page;
      for (unsigned i = 0; filled && i < sizeof page; ++i)
        filled = page[i] == 0xa5;
      oslab_judge_check_u64("heap.filled", oslab_judge_label("heap.filled"), oslab_judge_expected("heap.filled"), (uint64_t)filled);
      rc = oslab_task_run();
      oslab_judge_check_i64("a.run", oslab_judge_label("a.run"), oslab_judge_expected("a.run"), rc);
      int exited = terminal(task, 1);
      check_value("a.terminal", exited);
      task = 0;
      if (!exited || rc) goto end;
      uint64_t recycled = 0;
      rc = oslab_elf_course_recycle_rust(old.physical, &recycled);
      oslab_judge_check_i64("heap.recycle", oslab_judge_label("heap.recycle"), oslab_judge_expected("heap.recycle"), rc);
      if (rc)
        goto end;
      oslab_judge_check_u64("heap.same_pa", oslab_judge_label("heap.same_pa"), old.physical, recycled);
      bytes = oslab_course_input_copy(
          "lab6-user-heap/inputs/brk.exit-hygiene-b.elf", file, COURSE_ELF_MAX);
      rc = bytes > 0 ? oslab_task_create(file, (uint64_t)bytes, &task) : -22;
      oslab_judge_check_i64("b.create", oslab_judge_label("b.create"), oslab_judge_expected("b.create"), rc);
      if (rc) {
        (void)oslab_page_free(recycled);
        goto end;
      }
      space = 0;
      rc = oslab_task_address_space(task, &space);
      oslab_judge_check_i64("b.space", oslab_judge_label("b.space"), oslab_judge_expected("b.space"), rc);
      rc = rc == 0 ? oslab_space_map(space, UINT64_C(0x20000), recycled,
                                     OSLAB_MEM_READ | OSLAB_MEM_WRITE |
                                         OSLAB_MEM_USER)
                   : rc;
      oslab_judge_check_i64("b.map", oslab_judge_label("b.map"), oslab_judge_expected("b.map"), rc);
      if (rc) {
        (void)oslab_page_free(recycled);
        goto cleanup;
      }
      rc = oslab_task_run();
      oslab_judge_check_i64("b.run", oslab_judge_label("b.run"), oslab_judge_expected("b.run"), rc);
      if (read_result(space)) {
        check_value("b.break", (int64_t)result[0]);
        check_value("b.heap", (int64_t)result[1]);
        check_value("b.page", (int64_t)result[2]);
      }
      oslab_judge_check_u64("b.terminal", oslab_judge_label("b.terminal"), oslab_judge_expected("b.terminal"), (uint64_t)terminal(task, 1));
      task = 0;
    } else {
      rc = oslab_task_run();
      oslab_judge_check_i64("task.run", oslab_judge_label("task.run"), oslab_judge_expected("task.run"), rc);
      int read = read_result(space);
      oslab_judge_check_u64("fault.before", oslab_judge_label("fault.before"), oslab_judge_expected("fault.before"), read ? result[31] : 0);
      oslab_judge_check_u64("task.terminal", oslab_judge_label("task.terminal"), oslab_judge_expected("task.terminal"), (uint64_t)terminal(task, 2));
      task = 0;
    }
  }
  rc = oslab_elf_course_capacity(&after);
  oslab_judge_check_i64("pages.query", oslab_judge_label("pages.query"), oslab_judge_expected("pages.query"), rc);
  oslab_judge_check_u64("pages.restored", oslab_judge_label("pages.restored"), before, after);
  goto end;
cleanup:
  if (task && !terminal(task, 1))
    oslab_elf_course_stop("brk准备失败后任务尚未干净回收");
end:
  oslab_judge_case_end();
free:
  oslab_heap_free(file);
}
#define ENTRY(index, slug)                                                     \
  void oslab_judge_lab_6_case_##slug##_testcase(void) { run_case(index); }
OSLAB_BRK_ENTRIES(ENTRY)
#undef ENTRY
void oslab_judge_lab_6_group_brk_testcase(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i)
    run_case(i);
}

/* 本章入口仅运行当前实验，结束后返回调用处。 */
void oslab_judge_lab_6_testcase(void) { oslab_judge_lab_6_group_brk_testcase(); }
