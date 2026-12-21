/* 记录 A 的代码页。先确认能从分配器拿回该页，再单独测试同一页上的新指令。
 * 分配器可以按任意次序返回物理页。 */
#include "../course-elf.h"
#include "cases.h"
static uint8_t *elf;

extern int32_t oslab_elf_course_recycle_rust(uint64_t target, uint64_t *out);
static uint64_t word(const uint8_t *p) {
  uint64_t result = 0;
  for (unsigned i = 0; i < 8; ++i)
    result |= (uint64_t)p[i] << (i * 8);
  return result;
}
static int recycle_c(uint64_t target, uint64_t *out) {
  uint64_t *temporary = oslab_heap_alloc(OSLAB_JUDGE_POOL_PAGES * sizeof *temporary, 16);
  if (!temporary)
    return -12;
  unsigned count = 0;
  int result = -12;
  uint64_t selected = 0;
  while (count < OSLAB_JUDGE_POOL_PAGES) {
    uint64_t pa = 0;
    int rc = oslab_page_alloc(&pa);
    if (rc) {
      result = rc;
      break;
    }
    if (pa == target) {
      selected = pa;
      result = 0;
      break;
    }
    temporary[count++] = pa;
  }
  while (count) {
    int rc = oslab_page_free(temporary[--count]);
    if (rc)
      result = rc;
  }
  oslab_heap_free(temporary);
  if (!result)
    *out = selected;
  else if (selected)
    (void)oslab_page_free(selected);
  return result;
}
static int read_input(const char *path, uint64_t *bytes) {
  int64_t actual = oslab_course_input_copy(path, elf, COURSE_ELF_MAX);
  if (actual <= 0)
    return -22;
  *bytes = (uint64_t)actual;
  return 0;
}
static int finish(uint64_t task, int32_t expected) {
  int32_t status = -1;
  uint32_t reason = 0;
  int rc = oslab_task_join(task, &status, &reason);
  oslab_judge_signed_fact("task_join", rc);
  if (rc) {
    oslab_elf_course_stop("未能回收上一个任务");
    return 0;
  }
  oslab_judge_signed_fact("task_status", status);
  oslab_judge_fact("task_reason", reason);
  return status == expected && reason == 1;
}
/* 刚装了一部分就出错时，任务号清零还不够。再向分配器借一次，数数还剩几张。 */
static void count_after_failure(void) {
  /* 最多留 15 页，第 16 次一定要报告内存不足。即使实现有误也不能一直取下去。 */
  uint64_t pages[16];
  unsigned count = 0;
  int rc = 0;
  while (count < 16) {
    rc = oslab_page_alloc(&pages[count]);
    if (rc)
      break;
    ++count;
  }
  oslab_judge_check_u64("rollback.available", oslab_judge_label("rollback.available"),
                        oslab_judge_expected("rollback.available"), count);
  oslab_judge_check_i64("rollback.exhausted", oslab_judge_label("rollback.exhausted"),
                        oslab_judge_expected("rollback.exhausted"), rc);
  int first = 0;
  while (count) {
    rc = oslab_page_free(pages[--count]);
    if (rc && !first)
      first = rc;
  }
  oslab_judge_check_i64("rollback.release", oslab_judge_label("rollback.release"),
                        oslab_judge_expected("rollback.release"), first);
}

static void run_case_inner(unsigned index, const char *variant, const char *phase) {
  const struct recovery_case *row = &cases[index];
  oslab_judge_case_begin(5, "recovery", row->id, row->name, variant, phase);
  if (oslab_elf_course_blocked()) {
    oslab_judge_case_incomplete("PREREQUISITE", oslab_elf_course_blocked());
    return;
  }
  if (!elf) {
    oslab_judge_case_incomplete("INVALID", "内核堆中放不下 ELF");
    return;
  }
  int rc = oslab_elf_course_warm();
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "PREREQUISITE",
                                "尚未能创建和销毁空地址空间");
    return;
  }
  uint8_t *original = NULL;
  uint64_t before = 0, after = 0, bytes = 0, task = 0, owned = 0;
  rc = oslab_elf_course_capacity(&before);
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "FAIL",
                                "无法清点空闲页");
    return;
  }
  if (index == ELF_OOM_ROLLBACK) {
    const char *path =
        variant[0] == 'R'
            ? "lab5-elf/recovery/inputs/positive/rust/oslab-rust-user.elf"
            : "lab5-elf/recovery/inputs/positive/c/oslab-c-user.elf";
    if (read_input(path, &bytes)) {
      oslab_judge_case_incomplete("INVALID", "找不到要装载的 ELF");
      return;
    }
    original = oslab_heap_alloc(bytes, 16);
    if (!original) {
      oslab_judge_case_incomplete("INVALID", "没有空间保存 ELF 副本");
      return;
    }
    for (uint64_t i = 0; i < bytes; i++)
      original[i] = elf[i];
    uint64_t free = 0;
    /* 每轮留下几页由 catalog.toml 的 pressure.free 指定。用户栈本身就需要 16 页。 */
    uint64_t leave = oslab_judge_expected("pressure.free");
    rc = oslab_elf_course_hold(leave, &free);
    oslab_judge_check_i64("pressure.prepare", oslab_judge_label("pressure.prepare"), oslab_judge_expected("pressure.prepare"), rc);
    if (rc)
      goto end;
    oslab_judge_check_u64("pressure.free", oslab_judge_label("pressure.free"), leave, free);
    task = 123;
    int created = oslab_task_create(elf, bytes, &task);
    oslab_judge_check_i64("load.oom", oslab_judge_label("load.oom"), oslab_judge_expected("load.oom"), created);
    oslab_judge_check_u64("load.task_id", oslab_judge_label("load.task_id"), oslab_judge_expected("load.task_id"), task);
    int64_t changed = -1;
    for (uint64_t i = 0; i < bytes; ++i) {
      if (elf[i] != original[i]) {
        if (changed < 0)
          changed = (int64_t)i;
        elf[i] = original[i]; /* 仍用原始字节重试，避免把文件损坏误报为无法重试。 */
      }
    }
    oslab_judge_check_i64("input.changed_offset", oslab_judge_label("input.changed_offset"),
                          oslab_judge_expected("input.changed_offset"), changed);
    oslab_heap_free(original);
    original = NULL;
    count_after_failure();
    rc = oslab_elf_course_release();
    oslab_judge_check_i64("pressure.release", oslab_judge_label("pressure.release"), oslab_judge_expected("pressure.release"), rc);
    if (!created && task && !finish(task, 0))
      goto end;
    task = 0;
    rc = oslab_task_create(elf, bytes, &task);
    oslab_judge_check_i64("retry.load", oslab_judge_label("retry.load"), oslab_judge_expected("retry.load"), rc);
    if (rc)
      goto end;
    oslab_judge_output_begin();
    rc = oslab_task_run();
    oslab_judge_output_end();
    oslab_judge_check_i64("retry.run", oslab_judge_label("retry.run"), oslab_judge_expected("retry.run"), rc);
    oslab_judge_check_u64("retry.terminal", oslab_judge_label("retry.terminal"), oslab_judge_expected("retry.terminal"), (uint64_t)finish(task, 0));
  } else if (index == ELF_LOAD_REPEAT) {
    if (read_input("lab5-elf/recovery/inputs/positive/c/oslab-c-user.elf",
                   &bytes)) {
      oslab_judge_case_incomplete("INVALID", "找不到要连续装入三次的 C 程序");
      return;
    }
    int loaded = 1, ran = 1, joined = 1;
    uint64_t ids[3] = {0};
    unsigned distinct = 0;
    oslab_judge_output_begin();
    for (unsigned i = 0; i < 3; ++i) {
      task = 0;
      rc = oslab_task_create(elf, bytes, &task);
      if (rc) {
        loaded = 0;
        break;
      }
      ids[i] = task;
      int fresh = task != 0;
      for (unsigned j = 0; j < i; ++j)
        if (ids[j] == task)
          fresh = 0;
      distinct += fresh;
      if (oslab_task_run())
        ran = 0;
      int32_t status = -1;
      uint32_t reason = 0;
      rc = oslab_task_join(task, &status, &reason);
      if (rc || status != 0 || reason != 1)
        joined = 0;
      if (rc) {
        oslab_elf_course_stop("连续装入时 join 失败");
        break;
      }
    }
    oslab_judge_output_end();
    oslab_judge_check_u64("repeat.loads", oslab_judge_label("repeat.loads"), oslab_judge_expected("repeat.loads"), (uint64_t)loaded);
    /* 先连续收齐三次输出，再打印任务号，避免把诊断文字夹进用户输出。 */
    if (loaded) {
      oslab_judge_fact("task_id.1", ids[0]);
      oslab_judge_fact("task_id.2", ids[1]);
      oslab_judge_fact("task_id.3", ids[2]);
      oslab_judge_check_u64("repeat.distinct", oslab_judge_label("repeat.distinct"),
                            oslab_judge_expected("repeat.distinct"), distinct);
    }
    oslab_judge_check_u64("repeat.runs", oslab_judge_label("repeat.runs"), oslab_judge_expected("repeat.runs"), (uint64_t)ran);
    oslab_judge_check_u64("repeat.joins", oslab_judge_label("repeat.joins"), oslab_judge_expected("repeat.joins"), (uint64_t)joined);
  } else {
    if (read_input("lab5-elf/recovery/inputs/variants/variant-a.elf", &bytes)) {
      oslab_judge_case_incomplete("INVALID", "找不到程序 A");
      return;
    }
    rc = oslab_task_create(elf, bytes, &task);
    oslab_judge_check_i64("a.load", oslab_judge_label("a.load"), oslab_judge_expected("a.load"), rc);
    if (rc)
      goto end;
    void *space = 0;
    struct oslab_mapping a = {0};
    rc = oslab_task_address_space(task, &space);
    oslab_judge_check_i64("a.space", oslab_judge_label("a.space"), oslab_judge_expected("a.space"), rc);
    if (rc)
      goto drain_a;
    rc = oslab_space_lookup(space, UINT64_C(0x10000), &a);
    oslab_judge_check_i64("a.lookup", oslab_judge_label("a.lookup"), oslab_judge_expected("a.lookup"), rc);
    if (rc) {
    drain_a:
      /* 创建已成功。查询失败也要让 A 结束，避免它留在下一轮的就绪队列。 */
      (void)oslab_task_run();
      (void)finish(task, 33);
      goto end;
    }
    rc = oslab_task_run();
    oslab_judge_check_i64("a.run", oslab_judge_label("a.run"), oslab_judge_expected("a.run"), rc);
    int exited = finish(task, 33);
    oslab_judge_check_u64("a.terminal", oslab_judge_label("a.terminal"),
                          oslab_judge_expected("a.terminal"), (uint64_t)exited);
    task = 0;
    if (rc || !exited)
      goto end;
    rc = variant[0] == 'R' ? oslab_elf_course_recycle_rust(a.physical, &owned)
                           : recycle_c(a.physical, &owned);
    oslab_judge_check_i64("reuse.acquire", oslab_judge_label("reuse.acquire"), oslab_judge_expected("reuse.acquire"), rc);
    if (rc)
      goto end;
    oslab_judge_check_u64("reuse.same_pa", oslab_judge_label("reuse.same_pa"), a.physical, owned);
    if (index == ELF_PHYSICAL_REUSE) {
      /* 到这里已经验证了页的回收。测试 B 的指令属于下一项。 */
      oslab_judge_check_i64("reuse.cleanup", oslab_judge_label("reuse.cleanup"),
                            oslab_judge_expected("reuse.cleanup"), oslab_page_free(owned));
      goto capacity;
    }
    if (read_input("lab5-elf/recovery/inputs/variants/variant-b.elf", &bytes)) {
      (void)oslab_page_free(owned);
      oslab_judge_case_incomplete("INVALID", "找不到程序 B");
      return;
    }
    rc = oslab_task_create(elf, bytes, &task);
    oslab_judge_check_i64("b.load", oslab_judge_label("b.load"), oslab_judge_expected("b.load"), rc);
    if (rc)
      goto cleanup;
    space = 0;
    rc = oslab_task_address_space(task, &space);
    oslab_judge_check_i64("b.space", oslab_judge_label("b.space"), oslab_judge_expected("b.space"), rc);
    if (rc)
      goto cleanup;
    uint64_t replaced = 0;
    rc = oslab_space_unmap(space, UINT64_C(0x10000), &replaced);
    oslab_judge_check_i64("b.unmap", oslab_judge_label("b.unmap"), oslab_judge_expected("b.unmap"), rc);
    if (rc)
      goto cleanup;
    oslab_judge_check_i64("b.release", oslab_judge_label("b.release"), oslab_judge_expected("b.release"), oslab_page_free(replaced));
    rc = oslab_space_map(space, UINT64_C(0x10000), owned, 11);
    oslab_judge_check_i64("b.map_write", oslab_judge_label("b.map_write"), oslab_judge_expected("b.map_write"), rc);
    if (rc)
      goto cleanup;
    owned = 0;
    uint64_t ph = word(elf + 32), offset = word(elf + ph + 8),
             code = word(elf + ph + 32);
    oslab_judge_check_i64("b.copy", oslab_judge_label("b.copy"), oslab_judge_expected("b.copy"), oslab_space_copy_out(space, UINT64_C(0x10000), elf + offset, code));
    rc = oslab_space_unmap(space, UINT64_C(0x10000), &owned);
    oslab_judge_check_i64("b.revoke_write", oslab_judge_label("b.revoke_write"), oslab_judge_expected("b.revoke_write"), rc);
    if (rc)
      goto cleanup;
    rc = oslab_space_map(space, UINT64_C(0x10000), owned, 13);
    oslab_judge_check_i64("b.map_rx", oslab_judge_label("b.map_rx"), oslab_judge_expected("b.map_rx"), rc);
    if (rc)
      goto cleanup;
    owned = 0;
    struct oslab_mapping b = {0};
    rc = oslab_space_lookup(space, UINT64_C(0x10000), &b);
    oslab_judge_check_i64("b.lookup", oslab_judge_label("b.lookup"), oslab_judge_expected("b.lookup"), rc);
    oslab_judge_check_u64("b.same_pa", oslab_judge_label("b.same_pa"), a.physical, b.physical);
    oslab_judge_check_u64("b.rx", oslab_judge_label("b.rx"), oslab_judge_expected("b.rx"), b.permissions);
    rc = oslab_task_run();
    oslab_judge_check_i64("b.run", oslab_judge_label("b.run"), oslab_judge_expected("b.run"), rc);
    oslab_judge_check_u64("b.terminal", oslab_judge_label("b.terminal"), oslab_judge_expected("b.terminal"), (uint64_t)finish(task, 66));
    task = 0;
  cleanup:
    if (owned)
      oslab_judge_signed_fact("出错后归还代码页", oslab_page_free(owned));
    if (task) {
      /* 上面可能已经撤销 B 的入口映射。先运行，让 exit 或取指异常结束它。 */
      (void)oslab_task_run();
      (void)finish(task, 66);
    }
  }
capacity:
  rc = oslab_elf_course_capacity(&after);
  oslab_judge_check_i64("pages.query", oslab_judge_label("pages.query"), oslab_judge_expected("pages.query"), rc);
  oslab_judge_check_u64("pages.restored", oslab_judge_label("pages.restored"), before, after);
end:
  if (original)
    oslab_heap_free(original);
  oslab_judge_case_end();
}
static void run_case(unsigned index, const char *variant, const char *phase) {
  elf = oslab_heap_alloc(COURSE_ELF_MAX, 16);
  run_case_inner(index, variant, phase);
  oslab_heap_free(elf);
  elf = 0;
}

/* 按 catalog.toml 中的入口、变体和阶段调用 run_case。 */
#include "entries.inc"
