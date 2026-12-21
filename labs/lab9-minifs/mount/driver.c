/* 挂载、换根和卸载。这组只在内核里查找文件，不启动用户任务。 */
#include "../../support/course-resources/course-resources.h"
#include "../../support/judge/protocol.h"
#include <oslab/core-services.h>
#include <oslab/framework.h>
extern const char *oslab_judge_core_services_block_reason(void);
extern void oslab_judge_core_services_stop(const char *reason);
#define IMAGE_BYTES UINT64_C(823296)

struct core_case {
  const char *id, *name, *path;
  uint64_t bytes;
  unsigned rejected;
};
#include "cases.h"

static void seed_contents(char result[17]) {
  static const char digits[] = "0123456789abcdef";
  const uint8_t *file = 0;
  uint64_t length = 0;
  int32_t returned =
      oslab_minifs_lookup((const uint8_t *)"seed", 4, &file, &length);
  oslab_judge_signed_fact("lookup_seed_return", returned);
  oslab_judge_fact("lookup_seed_bytes", length);
  unsigned n = returned == 0 && file && length == 3 ? 3 : 0;
  for (unsigned i = 0; i < n; ++i) {
    result[i * 2] = digits[file[i] >> 4];
    result[i * 2 + 1] = digits[file[i] & 15];
  }
  result[n * 2] = 0;
}

static void run_mount(unsigned index) {
  const struct core_case *selected = &cases[index];
  oslab_judge_case_begin(9, "mount", selected->id, selected->name, "default",
                         "main");
  const char *blocked = oslab_judge_core_services_block_reason();
  if (blocked) {
    oslab_judge_case_incomplete("PREREQUISITE", blocked);
    return;
  }
  oslab_judge_text("[MiniFS] 为本次测试复制镜像。\n");
  uint8_t *clean = oslab_heap_alloc(IMAGE_BYTES, 16);
  uint8_t *storage = oslab_heap_alloc(IMAGE_BYTES + 2, 16);
  /* 镜像中的偏移相对于起点。换根用例故意把镜像起点放在奇数地址。 */
  uint8_t *input = storage;
  if (input && !selected->rejected)
    ++input;
  uint8_t *backup = oslab_heap_alloc(IMAGE_BYTES + 1, 16);
  int32_t unmount_result;
  int borrowed = 0;
  const char *incomplete = 0, *detail = 0;
  if (!clean || !input || !backup) {
    incomplete = "INVALID";
    detail = "课程提供堆无法准备三份镜像";
    goto cleanup;
  }
  int64_t clean_bytes = oslab_course_input_copy(
      "lab9-minifs/minifs/inputs/create-delete.img", clean, IMAGE_BYTES);
  int64_t bytes =
      oslab_course_input_copy(selected->path, input, IMAGE_BYTES + 1);
  if (clean_bytes != IMAGE_BYTES || bytes <= 0) {
    incomplete = "INVALID";
    detail = "随包课程镜像缺失或范围不符";
    goto cleanup;
  }
  oslab_judge_check_u64("input.bytes", oslab_judge_label("input.bytes"),
                        selected->bytes, (uint64_t)bytes);
  memcpy(backup, input, (size_t)bytes);

  oslab_judge_text("[MiniFS] 挂载第一张镜像，读取 seed。\n");
  int32_t mounted = oslab_minifs_mount(clean, IMAGE_BYTES);
  if (mounted == -38) {
    incomplete = "UNIMPLEMENTED";
    detail = "oslab_minifs_mount 返回 -38";
    goto cleanup;
  }
  borrowed = mounted == 0;
  oslab_judge_check_i64("seed.mount", oslab_judge_label("seed.mount"),
                        oslab_judge_expected("seed.mount"), mounted);
  char contents[17];
  seed_contents(contents);
  oslab_judge_check_text("seed.contents", oslab_judge_label("seed.contents"), 0,
                         contents);
  if (!selected->rejected) {
    /* 第一次 lookup 的视图已经用完。直接挂载第二张合法镜像，再查同名文件。 */
    oslab_judge_text("[MiniFS] 直接换到第二张镜像，再次读取 seed。\n");
    int32_t replaced = oslab_minifs_mount(input, (uint64_t)bytes);
    if (replaced == 0)
      borrowed = 1;
    oslab_judge_check_i64("replace.mount", oslab_judge_label("replace.mount"),
                          oslab_judge_expected("replace.mount"), replaced);
    seed_contents(contents);
    oslab_judge_check_text("replace.contents",
                           oslab_judge_label("replace.contents"), 0, contents);
    const uint8_t *missing = clean;
    uint64_t missing_bytes = 1;
    int32_t stale = oslab_minifs_lookup((const uint8_t *)"workload.elf", 12,
                                        &missing, &missing_bytes);
    oslab_judge_check_i64("replace.absent", oslab_judge_label("replace.absent"),
                          oslab_judge_expected("replace.absent"), stale);
    oslab_judge_check_u64(
        "replace.outputs", oslab_judge_label("replace.outputs"),
        oslab_judge_expected("replace.outputs"), !missing && !missing_bytes);
    oslab_judge_check_u64("replace.unchanged",
                          oslab_judge_label("replace.unchanged"),
                          oslab_judge_expected("replace.unchanged"),
                          memcmp(input, backup, (size_t)bytes) == 0);
    goto cleanup;
  }
  oslab_judge_text("[MiniFS] 尝试挂载损坏的镜像，检查输入和原来的根。\n");
  int32_t rejected = oslab_minifs_mount(input, (uint64_t)bytes);
  oslab_judge_signed_fact("bad_mount_return", rejected);
  if (rejected == 0)
    borrowed = 1;
  oslab_judge_check_i64("bad_mount.rejected",
                        oslab_judge_label("bad_mount.rejected"),
                        oslab_judge_expected("bad_mount.rejected"), rejected);
  uint64_t first = UINT64_MAX;
  for (int64_t i = 0; i < bytes; ++i)
    if (input[i] != backup[i]) {
      first = (uint64_t)i;
      break;
    }
  oslab_judge_check_u64("input.first_changed",
                        oslab_judge_label("input.first_changed"),
                        oslab_judge_expected("input.first_changed"), first);
  seed_contents(contents);
  oslab_judge_check_text("old_root.contents",
                         oslab_judge_label("old_root.contents"), 0, contents);
  int32_t unmounted = oslab_minifs_unmount();
  borrowed = unmounted != 0;
  oslab_judge_check_i64("retry.unmount", oslab_judge_label("retry.unmount"),
                        oslab_judge_expected("retry.unmount"), unmounted);
  int32_t retried = oslab_minifs_mount(clean, IMAGE_BYTES);
  if (retried == 0)
    borrowed = 1;
  oslab_judge_check_i64("retry.mount", oslab_judge_label("retry.mount"),
                        oslab_judge_expected("retry.mount"), retried);
  seed_contents(contents);
  oslab_judge_check_text("retry.contents", oslab_judge_label("retry.contents"),
                         0, contents);

cleanup:
  /* 即使卸载返回成功，也要确认旧根已不可见。检查期间两张镜像都还有效。 */
  unmount_result = oslab_minifs_unmount();
  oslab_judge_check_i64("cleanup.unmount", oslab_judge_label("cleanup.unmount"),
                        oslab_judge_expected("cleanup.unmount"),
                        unmount_result);
  if (unmount_result == 0)
    borrowed = 0;
  if (!incomplete && !selected->rejected) {
    const uint8_t *file = clean;
    uint64_t length = 1;
    int32_t lookup =
        oslab_minifs_lookup((const uint8_t *)"seed", 4, &file, &length);
    oslab_judge_check_i64("unmounted.absent",
                          oslab_judge_label("unmounted.absent"),
                          oslab_judge_expected("unmounted.absent"), lookup);
    oslab_judge_check_u64(
        "unmounted.outputs", oslab_judge_label("unmounted.outputs"),
        oslab_judge_expected("unmounted.outputs"), !file && !length);
    if (lookup == 0)
      borrowed = 1;
  }
  oslab_heap_free(backup);
  if (borrowed) {
    oslab_judge_text("[MiniFS] 旧根可能仍在使用，保留两张镜像。\n");
    oslab_judge_core_services_stop(
        "上一个用例卸载后仍可能持有镜像，请先检查它的结果。");
  } else {
    oslab_heap_free(storage);
    oslab_heap_free(clean);
  }
  if (incomplete)
    oslab_judge_case_incomplete(incomplete, detail);
  else
    oslab_judge_case_end();
}

void oslab_judge_lab_9_group_mount_testcase(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i)
    run_mount(i);
}

#define OSLAB_MOUNT_ENTRY(index, name)                                         \
  void name(void) { run_mount(index); }
OSLAB_MINIFS_ENTRIES(OSLAB_MOUNT_ENTRY)
#undef OSLAB_MOUNT_ENTRY
