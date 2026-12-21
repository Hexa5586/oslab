/* 先分完再归还。第二轮还得分到同样多的页，才能知道第一轮有没有丢页。 */
#include "adapter.h"
#include "layout.h"
#include "protocol.h"
#include <stdint.h>

/* 记录放在内核 BSS 中，避免测量本身占掉普通页。 */
static uint64_t held[OSLAB_PHYS_INVENTORY_PAGES];
static uint8_t live[OSLAB_PHYS_INVENTORY_PAGES];

static int in_pool(uint64_t pa) {
  return pa >= OSLAB_PHYS_START && pa < OSLAB_PHYS_END && !(pa & 4095);
}

static unsigned slot(uint64_t pa) {
  return (unsigned)((pa - OSLAB_PHYS_START) / 4096);
}

static int retain(uint64_t pa) {
  if (!in_pool(pa) || live[slot(pa)])
    return 0;
  live[slot(pa)] = 1;
  return 1;
}

static void clear_live(void) {
  for (unsigned i = 0; i < OSLAB_PHYS_INVENTORY_PAGES; ++i)
    live[i] = 0;
}

/* C 和 Rust 各跑一遍，使用同一组判据。 */
static unsigned case_index;
static const char *ids[] = {"phys.unique", "phys.exhaustion", "phys.reuse",
                            "phys.reservations"};

void oslab_phys_cycle_begin(unsigned index, const char *variant) {
  case_index = index;
  oslab_judge_case_begin(4, "physical-pages", ids[index], 0, variant, "main");
  oslab_judge_text("[物理页] 逐页申请，直到没有空闲页。\n");
}

static void check(const char *id, int64_t actual) {
  oslab_judge_check_i64(id, oslab_judge_label(id), oslab_judge_expected(id),
                        actual);
}

static void count(const char *id, unsigned expected, unsigned actual) {
  oslab_judge_check_u64(id, oslab_judge_label(id), expected, actual);
}

void oslab_phys_invalid_free(int32_t unaligned, int32_t reserved,
                             int32_t twice) {
  check("free.unaligned", unaligned);
  check("free.reserved", reserved);
  check("free.twice", twice);
}

void oslab_phys_cycle_finish(unsigned n, unsigned clean, unsigned restore,
                             unsigned restored_free, int32_t restored_terminal,
                             unsigned unique, unsigned valid, int32_t last,
                             uint64_t output, unsigned reuse) {
  if (last == -38) {
    oslab_judge_case_incomplete("UNIMPLEMENTED", "oslab_page_alloc 返回了 -38");
    return;
  }
  if (case_index == 3 && (!n || clean != n)) {
    oslab_judge_case_incomplete(
        "FAIL", !n ? "没有分到可供归还的页"
                   : "合法页归还失败，请先核对 oslab_page_free");
    return;
  }
  check("inventory.count", n);
  count("cleanup.count", n, clean);
  check("restore.count", restore);
  count("restore.free", restore, restored_free);
  check("restore.complete", restore == OSLAB_PHYS_INVENTORY_PAGES &&
                                restored_terminal == -12 &&
                                restored_free == restore);
  switch (case_index) {
  case 0:
    check("allocation.unique", unique);
    check("allocation.aligned", valid);
    break;
  case 1:
    check("allocation.exhausted", last);
    oslab_judge_check_u64("allocation.output",
                          oslab_judge_label("allocation.output"),
                          oslab_judge_expected("allocation.output"), output);
    break;
  case 2:
    check("allocation.reused", reuse);
    break;
  case 3:
    check("allocation.reservations", valid);
    break;
  }
  oslab_judge_case_end();
}

/* 满池时只归还一张。下次申请没有别的选择，便于检查回收。 */
static int reuse_one(unsigned n) {
  unsigned middle = n / 2;
  uint64_t chosen = held[middle], pa = 0;
  if (oslab_page_free(chosen) != 0)
    return 0;
  live[slot(chosen)] = 0;
  held[middle] = 0;
  if (oslab_page_alloc(&pa) != 0 || !retain(pa))
    return 0;
  held[middle] = pa;
  return pa == chosen && oslab_page_alloc(&pa) == -12;
}

static void run_c(unsigned index) {
  oslab_phys_cycle_begin(index, "C");
  clear_live();
  unsigned n = 0, clean = 0, restore = 0, restored_free = 0;
  int unique = 1, valid = 1;
  uint64_t pa;
  int32_t last;
  for (;;) {
    pa = 123;
    last = oslab_page_alloc(&pa);
    if (last)
      break;
    if (!retain(pa)) {
      if (in_pool(pa))
        unique = 0;
      else
        valid = 0;
      break;
    }
    held[n++] = pa;
  }
  uint64_t output = pa;
  int full = last == -12 && n == OSLAB_PHYS_INVENTORY_PAGES;
  int reuse = index == 2 && full && reuse_one(n);

  /* 不让对齐错误悄悄释放第一张页。在归还之前试一次，随后仍要能正常归还。 */
  int32_t unaligned = 0, reserved = 0;
  if (index == 3 && n) {
    unaligned = oslab_page_free(held[0] + 1);
    reserved = oslab_page_free(OSLAB_PHYS_START - 4096);
  }
  for (unsigned i = 0; i < n; ++i) {
    if (!held[i])
      continue;
    if (oslab_page_free(held[i]) == 0) {
      ++clean;
      if (index == 3 && i == 0)
        oslab_phys_invalid_free(unaligned, reserved, oslab_page_free(held[i]));
    } else {
      oslab_judge_fact("physical.cleanup_error", held[i]);
    }
  }

  oslab_judge_text("[物理页] 再分配一轮，检查归还后还有多少页可用。\n");
  clear_live();
  int32_t terminal;
  for (;;) {
    uint64_t actual = 0;
    terminal = oslab_page_alloc(&actual);
    if (terminal || !retain(actual))
      break;
    held[restore++] = actual;
  }
  for (unsigned i = 0; i < restore; ++i)
    if (oslab_page_free(held[i]) == 0)
      ++restored_free;
  oslab_phys_cycle_finish(n, clean, restore, restored_free, terminal, unique,
                          valid, last, output, reuse);
}

void oslab_phys_course_run_c(void) {
  for (unsigned index = 0; index < 4; ++index)
    run_c(index);
}
void oslab_phys_course_run_rust(void) {
  for (unsigned index = 0; index < 4; ++index)
    oslab_phys_case_run_rust(index);
}
void oslab_judge_lab_4_group_physical_pages_testcase(void) {
  oslab_phys_course_run_c();
  oslab_phys_course_run_rust();
}

/* 单独调用时也要跑完两种调用程序。 */
#define PHYSICAL_CASE(slug, index)                                             \
  void oslab_judge_lab_4_case_##slug##_testcase(void) {                        \
    run_c(index);                                                              \
    oslab_phys_case_run_rust(index);                                           \
  }
PHYSICAL_CASE(phys_unique, 0)
PHYSICAL_CASE(phys_exhaustion, 1)
PHYSICAL_CASE(phys_reuse, 2)
PHYSICAL_CASE(phys_reservations, 3)
