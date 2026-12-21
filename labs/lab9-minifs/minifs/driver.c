/* 每个用例使用可写的镜像副本。用户程序结束后，从镜像核对目录变化。 */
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
  uint64_t stage_offset;
};
#include "cases.h"

static int same(const char *a, const char *b) {
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}
static void put64(uint8_t *p, uint64_t value) {
  for (unsigned i = 0; i < 8; ++i)
    p[i] = (uint8_t)(value >> (8 * i));
}
static uint32_t read32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

/* create-delete 有 8 项。capacity 另有一项大槽，必须跳过。 */
enum { MAX_ENTRIES = 9 };
static int directory_transition(const uint8_t *before, const uint8_t *after,
                                unsigned count, uint32_t ordinary,
                                const char *name, int deleting, int no_change) {
  uint8_t expected[MAX_ENTRIES * 64];
  memcpy(expected, before, count * 64);
  if (!no_change) {
    unsigned slot = count, length = 0;
    while (name[length])
      ++length;
    for (unsigned i = 0; i < count; ++i) {
      const uint8_t *entry = before + i * 64;
      if (!deleting && entry[0] == 0 && read32(entry + 60) == ordinary) {
        slot = i;
        break;
      }
      if (deleting && entry[0] == 1 && entry[1] == length &&
          memcmp(entry + 8, name, length) == 0) {
        slot = i;
        break;
      }
    }
    oslab_judge_fact("metadata_expected_slot", slot);
    if (slot == count)
      return 0;
    memset(expected + slot * 64, 0, 56);
    if (!deleting) {
      expected[slot * 64] = 1;
      expected[slot * 64 + 1] = (uint8_t)length;
      memcpy(expected + slot * 64 + 8, name, length);
    }
  }
  for (unsigned i = 0; i < count * 64; ++i)
    if (expected[i] != after[i]) {
      oslab_judge_fact("metadata_first_difference", i);
      oslab_judge_fact("metadata_expected_byte", expected[i]);
      oslab_judge_fact("metadata_actual_byte", after[i]);
      return 0;
    }
  return 1;
}
static void run_filesystem(unsigned index, int interop) {
  static const struct core_case rust_case = {
      "Rust-wrapper-roundtrip", 0,
      "lab9-minifs/minifs-interop/inputs/rust-workload.img", IMAGE_BYTES, 0};
  const struct core_case *selected = interop ? &rust_case : &cases[index];
  oslab_judge_case_begin(9, interop ? "minifs-interop" : "minifs", selected->id,
                         selected->name, "default", "main");
  const char *blocked = oslab_judge_core_services_block_reason();
  if (blocked) {
    oslab_judge_case_incomplete("PREREQUISITE", blocked);
    return;
  }
  oslab_judge_text("[MiniFS] 为本次测试复制镜像。\n");
  uint8_t *input = oslab_heap_alloc(IMAGE_BYTES, 16);
  uint8_t *elf = 0;
  int32_t unmount_result;
  int borrowed = 0;
  unsigned unreaped = 0;
  const char *incomplete = 0, *detail = 0;
  if (!input) {
    incomplete = "INVALID";
    detail = "内核堆不足，无法复制文件镜像";
    goto cleanup;
  }
  int64_t bytes = oslab_course_input_copy(selected->path, input, IMAGE_BYTES);
  if (bytes != IMAGE_BYTES) {
    incomplete = "INVALID";
    detail = "随包课程镜像缺失或长度不符";
    goto cleanup;
  }
  oslab_judge_check_u64("input.bytes", oslab_judge_label("input.bytes"),
                        selected->bytes, (uint64_t)bytes);
  /* 挂载前保存普通槽的容量。后面逐项核对目录，不再复制整张镜像。 */
  uint32_t ordinary = read32(input + 20);
  int32_t mounted = oslab_minifs_mount(input, (uint64_t)bytes);
  if (mounted == -38) {
    incomplete = "UNIMPLEMENTED";
    detail = "oslab_minifs_mount 返回 -38";
    goto cleanup;
  }
  borrowed = mounted == 0;
  oslab_judge_check_i64("image.mount", oslab_judge_label("image.mount"),
                        oslab_judge_expected("image.mount"), mounted);
  const uint8_t *file = 0;
  uint64_t n = 0;
  int32_t looked =
      mounted == 0
          ? oslab_minifs_lookup(
                (const uint8_t *)(interop ? "minifs-rust" : "workload.elf"),
                interop ? 11 : 12, &file, &n)
          : -1;
  oslab_judge_check_i64("image.lookup", oslab_judge_label("image.lookup"),
                        oslab_judge_expected("image.lookup"), looked);
  if (looked != 0 || !file || n > 1048576) {
    incomplete = "FAIL";
    detail = "查找用户程序失败，或返回的文件过大";
    goto cleanup;
  }
  elf = oslab_heap_alloc((size_t)n, 16);
  if (!elf) {
    incomplete = "INVALID";
    detail = "内核堆不足，无法复制 ELF";
    goto cleanup;
  }
  /* 首次运行前复制一次。用户任务会修改文件，之后只在独立 ELF 副本上更新阶段号。
   */
  memcpy(elf, file, (size_t)n);
  unsigned stages = !interop && same(selected->id, "create-delete") ? 3
                    : !interop && same(selected->id, "capacity")    ? 9
                                                                    : 1;
  unsigned created = 0, joined = 0, exit_matches = 0, normal_exits = 0,
           metadata = 0;
  unsigned count = stages == 9 ? 9 : 8;
  for (unsigned stage = 0; stage < stages; ++stage) {
    uint8_t before[MAX_ENTRIES * 64];
    if (stages > 1) {
      memcpy(before, input + 64, count * 64);
      if (selected->stage_offset + 8 > n) {
        incomplete = "INVALID";
        detail = "课程阶段输入不在实际ELF载荷内";
        break;
      }
      put64(elf + selected->stage_offset, stage);
    }
    uint64_t id = 0;
    oslab_judge_fact("user_stage", stage);
    oslab_judge_text("[MiniFS] 创建无参任务，用 join 等待它结束。\n");
    int32_t made = oslab_task_create(elf, n, &id);
    oslab_judge_signed_fact("task_create_return", made);
    oslab_judge_fact("task_id", id);
    if (made == -38) {
      incomplete = "UNIMPLEMENTED";
      detail = "oslab_task_create 返回 -38";
      break;
    }
    if (made == 0)
      ++unreaped;
    if (made != 0 || !id)
      break;
    ++created;
    int32_t status = -999;
    uint32_t reason = 99;
    int32_t result = oslab_task_join(id, &status, &reason);
    oslab_judge_signed_fact("task_join_return", result);
    oslab_judge_signed_fact("task_exit_status", status);
    oslab_judge_fact("task_exit_reason", reason);
    if (result == 0) {
      ++joined;
      --unreaped;
    }
    if (result == 0 && status == 0)
      ++exit_matches;
    if (result == 0 && reason == 1)
      ++normal_exits;
    if (stages > 1) {
      const char *name =
          stages == 3 ? "new"
          : stage < 6
              ? (const char *const[]){"a", "b", "c", "d", "e", "f"}[stage]
          : stage == 7 ? "d"
                       : "g";
      if (directory_transition(before, input + 64, count, ordinary, name,
                               stages == 3 ? stage == 1 : stage == 7,
                               stages == 9 && stage == 6))
        ++metadata;
    }
    if (result != 0 || status != 0 || reason != 1)
      break;
  }
  oslab_judge_check_u64("tasks.created", oslab_judge_label("tasks.created"),
                        stages, created);
  oslab_judge_check_u64("tasks.joined", oslab_judge_label("tasks.joined"),
                        stages, joined);
  oslab_judge_check_u64("tasks.exit_matches",
                        oslab_judge_label("tasks.exit_matches"), stages,
                        exit_matches);
  oslab_judge_check_u64("tasks.normal_exits",
                        oslab_judge_label("tasks.normal_exits"), stages,
                        normal_exits);
  if (stages > 1)
    oslab_judge_check_u64("metadata.transitions",
                          oslab_judge_label("metadata.transitions"), stages,
                          metadata);
cleanup:
  /* 卸载失败时保留镜像，以免内核还在使用这段内存。 */
  unmount_result = oslab_minifs_unmount();
  if (unmount_result == 0)
    borrowed = 0;
  oslab_judge_check_i64("cleanup.unmount", oslab_judge_label("cleanup.unmount"),
                        oslab_judge_expected("cleanup.unmount"),
                        unmount_result);
  oslab_heap_free(elf);
  if (!borrowed) {
    oslab_heap_free(input);
  } else
    oslab_judge_text("[MiniFS] 卸载失败，保留内核可能还在使用的镜像。\n");
  if (borrowed || unreaped)
    oslab_judge_core_services_stop(
        "上一个用例未能卸载镜像或回收任务，请先检查它的结果。");
  if (incomplete)
    oslab_judge_case_incomplete(incomplete, detail);
  else
    oslab_judge_case_end();
}
void oslab_judge_lab_9_group_minifs_testcase(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i)
    run_filesystem(i, 0);
}
#define OSLAB_MINIFS_ENTRY(index, name)                                        \
  void name(void) { run_filesystem(index, 0); }
OSLAB_MINIFS_ENTRIES(OSLAB_MINIFS_ENTRY)
#undef OSLAB_MINIFS_ENTRY
void oslab_judge_lab_9_case_Rust_wrapper_roundtrip_testcase(void) {
  run_filesystem(0, 1);
}
void oslab_judge_lab_9_group_minifs_interop_testcase(void) {
  run_filesystem(0, 1);
}
