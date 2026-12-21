/* 按实际 ELF 比对借用空间的内容和权限。被拒绝的文件不能影响下一次创建。 */
#include "../course-elf.h"
#include "cases.h"
static uint8_t *file, *saved;
static uint8_t observed[4096];
static uint64_t word(const uint8_t *p) {
  uint64_t out = 0;
  for (unsigned i = 0; i < 8; ++i)
    out |= (uint64_t)p[i] << (i * 8);
  return out;
}
static int expected_bytes(void *space, uint64_t va, const uint8_t *source,
                          uint64_t bytes, int zero) {
  uint64_t offset = 0;
  while (offset < bytes) {
    uint64_t count = bytes - offset;
    if (count > sizeof observed)
      count = sizeof observed;
    int64_t rc = oslab_space_copy_in(space, observed, va + offset, count);
    if (rc != (int64_t)count) {
      oslab_judge_signed_fact("copy_return", rc);
      return 0;
    }
    for (uint64_t i = 0; i < count; ++i)
      if (observed[i] != (zero ? 0 : source[offset + i])) {
        oslab_judge_fact("first_difference_va", va + offset + i);
        oslab_judge_fact("expected_byte", zero ? 0 : source[offset + i]);
        oslab_judge_fact("actual_byte", observed[i]);
        return 0;
      }
    offset += count;
  }
  return 1;
}
/* 这四个成功用例的文件都由构建工具核对过，恰好有三个可装载段。 */
static int image_contents(void *space, const uint8_t *elf) {
  uint64_t ph = word(elf + 32);
  unsigned count = elf[56] | (unsigned)elf[57] << 8;
  for (unsigned i = 0; i < count; ++i) {
    const uint8_t *p = elf + ph + i * 56;
    uint64_t offset = word(p + 8), va = word(p + 16), filesz = word(p + 32),
             memsz = word(p + 40);
    /* 测试文件的三个段都对齐到页首，末页中未使用的部分也应为零。 */
    uint64_t mapped = (memsz + 4095) & ~UINT64_C(4095);
    if (!expected_bytes(space, va, elf + offset, filesz, 0) ||
        !expected_bytes(space, va + filesz, 0, mapped - filesz, 1))
      return 0;
  }
  return 1;
}
static int image_permissions(void *space, const uint8_t *elf) {
  uint64_t ph = word(elf + 32);
  unsigned count = elf[56] | (unsigned)elf[57] << 8;
  for (unsigned i = 0; i < count; ++i) {
    const uint8_t *p = elf + ph + i * 56;
    unsigned flags = p[4];
    uint64_t expected = 8 | ((flags & 4) ? 1 : 0) | ((flags & 2) ? 2 : 0) |
                        ((flags & 1) ? 4 : 0);
    for (uint64_t va = word(p + 16); va < word(p + 16) + word(p + 40);
         va = (va & ~UINT64_C(4095)) + 4096) {
      struct oslab_mapping map = {0};
      if (oslab_space_lookup(space, va, &map) != 0 ||
          map.permissions != expected || map.page_bytes != 4096)
        return 0;
    }
  }
  struct oslab_mapping map = {0};
  for (uint64_t va = UINT64_C(0x3ffffe0000); va < UINT64_C(0x3fffff0000); va += 4096) {
    if (oslab_space_lookup(space, va, &map) != 0 ||
        map.permissions != 11 || map.page_bytes != 4096) {
      oslab_judge_fact("stack_page_va", va);
      return 0;
    }
  }
  return oslab_space_lookup(space, UINT64_C(0x3ffffdf000), &map) == -2;
}
static int finish_task(uint64_t id, const char *prefix, int32_t status_expected,
                       uint32_t reason_expected) {
  int32_t status = -1;
  uint32_t reason = 0;
  oslab_judge_text(
      "[ELF] 等待任务退出并回收。\n");
  int rc = oslab_task_join(id, &status, &reason);
  oslab_judge_signed_fact(prefix, rc);
  if (rc) {
    oslab_elf_course_stop("未能回收上一个任务");
    return 0;
  }
  return status == status_expected && reason == reason_expected;
}
/* 每个小程序只触发一次异常。运行失败和正常退出都不能算作保护生效。 */
static int run_permission_probe(const struct image_probe *probe) {
  const char *id = probe->check;
  const char *label = oslab_judge_label(id);
  oslab_judge_text("[ELF] ");
  oslab_judge_text(label);
  oslab_judge_text("\n");
  int64_t bytes = oslab_course_input_copy(probe->path, file, COURSE_ELF_MAX);
  uint64_t task = 0;
  int rc = bytes > 0 ? oslab_task_create(file, (uint64_t)bytes, &task) : -22;
  uint32_t reason = 0;
  if (rc) {
    oslab_judge_signed_fact("permission_create", rc);
  } else {
    rc = oslab_task_run();
    if (rc)
      oslab_judge_signed_fact("permission_run", rc);
    int32_t status = -1;
    int joined = oslab_task_join(task, &status, &reason);
    if (joined) {
      oslab_judge_signed_fact("permission_join", joined);
      oslab_elf_course_stop("权限检查的任务未能回收");
      return 0;
    }
    if (reason != 2)
      oslab_judge_signed_fact("permission_status", status);
  }
  oslab_judge_check_u64(id, label, oslab_judge_expected(id), rc ? 0 : reason);
  return 1;
}

static int input_unchanged(int64_t bytes) {
  for (int64_t i = 0; i < bytes; ++i)
    if (file[i] != saved[i]) {
      oslab_judge_fact("first_changed_offset", (uint64_t)i);
      return 0;
    }
  return 1;
}

/* 每次只改一个字段。每一份都要独立查返回值、输出任务号和输入原件。 */
static int check_extra_rejection(const struct image_probe *probe) {
  const char *id = probe->check;
  int64_t bytes = oslab_course_input_copy(probe->path, file, COURSE_ELF_MAX);
  if (bytes <= 0 || (uint64_t)bytes != cases[probe->owner].bytes) {
    oslab_judge_case_incomplete("INVALID", "本次格式检查所需的 ELF 不存在或长度有误");
    return 0;
  }
  for (int64_t i = 0; i < bytes; ++i)
    saved[i] = file[i];
  uint64_t task = 123;
  int rc = oslab_task_create(file, (uint64_t)bytes, &task);
  oslab_judge_check_i64(id, oslab_judge_label(id), oslab_judge_expected(id), rc);
  if (!rc && task)
    finish_task(task, "rejected_task_join", 0, 1);
  if (task || !input_unchanged(bytes)) {
    oslab_judge_fact("rejected_task_id", task);
    oslab_judge_case_incomplete("FAIL", "拒绝装载时要清零任务号，保留原文件");
    return 0;
  }
  return 1;
}

static void run_case_inner(unsigned index) {
  const struct elf_case *row = &cases[index];
  oslab_judge_case_begin(5, "loader", row->id, row->name, "default", "main");
  if (oslab_elf_course_blocked()) {
    oslab_judge_case_incomplete("PREREQUISITE", oslab_elf_course_blocked());
    return;
  }
  if (!file || !saved) {
    oslab_judge_case_incomplete("INVALID", "内核堆放不下 ELF 和它的副本");
    return;
  }
  int rc = oslab_elf_course_warm();
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "PREREQUISITE",
                                "无法创建空的用户地址空间");
    return;
  }
  uint64_t before = 0, after = 0;
  rc = oslab_elf_course_capacity(&before);
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "FAIL",
                                "查询可用页数失败");
    return;
  }
  int64_t bytes = oslab_course_input_copy(row->path, file, COURSE_ELF_MAX);
  if (bytes <= 0 || (uint64_t)bytes != row->bytes) {
    oslab_judge_case_incomplete("INVALID", "找不到 ELF 或文件长度不符");
    return;
  }
  for (int64_t i = 0; i < bytes; ++i)
    saved[i] = file[i];
  /* 失败必须写回 0。预先放一个非零数，才能分辨接口有没有写过它。 */
  uint64_t task = row->rejected ? 123 : 0;
  rc = oslab_task_create(file, (uint64_t)bytes, &task);
  if (rc == -38) {
    oslab_judge_case_incomplete("UNIMPLEMENTED", "尚未实现 oslab_task_create");
    return;
  }
  oslab_judge_check_i64("load.return", oslab_judge_label("load.return"), oslab_judge_expected("load.return"), rc);
  oslab_judge_check_u64("load.task_id", oslab_judge_label("load.task_id"), oslab_judge_expected("load.task_id"), row->rejected ? task : (task != 0));
  int unchanged = input_unchanged(bytes);
  oslab_judge_check_u64("input.unchanged", oslab_judge_label("input.unchanged"), oslab_judge_expected("input.unchanged"), (uint64_t)unchanged);
  if (row->rejected) {
    if (!rc && task && !finish_task(task, "unexpected_task_join", 0, 1))
      goto end;
    for (unsigned i = 0; i < sizeof extra_rejections / sizeof extra_rejections[0]; ++i) {
      if (extra_rejections[i].owner == index && !check_extra_rejection(&extra_rejections[i]))
        return;
    }
    rc = oslab_elf_course_capacity(&after);
    oslab_judge_check_i64("pages.query", oslab_judge_label("pages.query"), oslab_judge_expected("pages.query"), rc);
    oslab_judge_check_u64("pages.unchanged", oslab_judge_label("pages.unchanged"), before, after);
    bytes = oslab_course_input_copy("lab5-elf/loader/inputs/elf.load-c.elf",
                                    file, COURSE_ELF_MAX);
    task = 0;
    rc = bytes > 0 ? oslab_task_create(file, (uint64_t)bytes, &task) : -22;
    oslab_judge_check_i64("retry.load", oslab_judge_label("retry.load"), oslab_judge_expected("retry.load"), rc);
    if (rc)
      goto end;
    oslab_judge_text(
        "[ELF] 用合法程序重试。\n");
    oslab_judge_output_begin();
    rc = oslab_task_run();
    oslab_judge_output_end();
    oslab_judge_check_i64("retry.run", oslab_judge_label("retry.run"), oslab_judge_expected("retry.run"), rc);
    int32_t status = -1;
    uint32_t reason = 0;
    rc = oslab_task_join(task, &status, &reason);
    oslab_judge_check_i64("retry.join", oslab_judge_label("retry.join"), oslab_judge_expected("retry.join"), rc);
    if (!rc) {
      oslab_judge_check_i64("retry.status", oslab_judge_label("retry.status"), oslab_judge_expected("retry.status"), status);
      oslab_judge_check_u64("retry.reason", oslab_judge_label("retry.reason"), oslab_judge_expected("retry.reason"), reason);
    } else {
      oslab_elf_course_stop("重试时无法回收任务");
    }
  } else {
    if (rc)
      goto end;
    void *space = 0;
    rc = oslab_task_address_space(task, &space);
    int borrowed = rc == 0 && space != 0;
    oslab_judge_check_i64("space.borrow", oslab_judge_label("space.borrow"), oslab_judge_expected("space.borrow"), rc);
    oslab_judge_check_u64("image.contents", oslab_judge_label("image.contents"), oslab_judge_expected("image.contents"), borrowed ? (uint64_t)image_contents(space, file) : 0);
    oslab_judge_check_u64("image.permissions", oslab_judge_label("image.permissions"), oslab_judge_expected("image.permissions"), borrowed ? (uint64_t)image_permissions(space, file)
                                  : 0);
    oslab_judge_text(
        "[ELF] 开始运行用户程序。\n");
    oslab_judge_output_begin();
    rc = oslab_task_run();
    oslab_judge_output_end();
    oslab_judge_check_i64("run.return", oslab_judge_label("run.return"), oslab_judge_expected("run.return"), rc);
    if (borrowed && rc == 0) {
      /* run 已经返回，但在 join 之前，这个空间仍归任务所有。 */
      int32_t destroyed = oslab_space_destroy(space);
      oslab_judge_check_i64("space.destroy.borrowed", oslab_judge_label("space.destroy.borrowed"), oslab_judge_expected("space.destroy.borrowed"), destroyed);
      if (destroyed != oslab_judge_expected("space.destroy.borrowed")) {
        /* 若销毁成功，句柄已经失效，不能再用它。 */
        oslab_elf_course_stop("任务仍持有此空间，销毁时应返回 -EPERM");
        goto end;
      }
    } else {
      oslab_judge_text("[ELF] 未借到空间或程序运行失败，跳过 destroy，尝试回收任务。\n");
    }
    int32_t status = -1;
    uint32_t reason = 0;
    rc = oslab_task_join(task, &status, &reason);
    oslab_judge_check_i64("join.return", oslab_judge_label("join.return"), oslab_judge_expected("join.return"), rc);
    oslab_judge_check_i64("exit.status", oslab_judge_label("exit.status"), oslab_judge_expected("exit.status"), status);
    oslab_judge_check_u64("exit.reason", oslab_judge_label("exit.reason"), oslab_judge_expected("exit.reason"), reason);
    if (rc) {
      oslab_elf_course_stop("没有取回任务的退出结果，请检查 join");
      goto end;
    }
    for (unsigned i = 0; i < sizeof probes / sizeof probes[0]; ++i) {
      const struct image_probe *probe = &probes[i];
      if (probe->owner != index)
        continue;
      if (!run_permission_probe(probe))
        goto end;
    }
  }
  rc = oslab_elf_course_capacity(&after);
  oslab_judge_check_i64("pages.final_query", oslab_judge_label("pages.final_query"), oslab_judge_expected("pages.final_query"), rc);
  oslab_judge_check_u64("pages.restored", oslab_judge_label("pages.restored"), before, after);
end:
  oslab_judge_case_end();
}
/* 把文件和副本放在内核堆里，省下栈空间。 */
static void run_case(unsigned index) {
  file = oslab_heap_alloc(COURSE_ELF_MAX, 16);
  saved = oslab_heap_alloc(COURSE_ELF_MAX, 16);
  run_case_inner(index);
  oslab_heap_free(saved);
  oslab_heap_free(file);
  saved = 0;
  file = 0;
}
#define ENTRY(index, slug)                                                     \
  void oslab_judge_lab_5_case_##slug##_testcase(void) { run_case(index); }
OSLAB_ELF_ENTRIES(ENTRY)
#undef ENTRY
void oslab_judge_lab_5_group_loader_testcase(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i)
    run_case(i);
}
