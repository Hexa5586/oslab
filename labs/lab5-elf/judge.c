/* 想知道本次运行少还了几张页，可以在运行前后各数一次。
 * 用正常的分配和归还接口，页数只统计到第一次 -ENOMEM。 */
#include "course-elf.h"
static uint64_t *held;
static unsigned held_count;
static const char *blocked;
void oslab_elf_course_stop(const char *reason) { blocked = reason; }
const char *oslab_elf_course_blocked(void) { return blocked; }

int oslab_elf_course_release(void) {
  int first = 0;
  while (held_count) {
    int rc = oslab_page_free(held[--held_count]);
    if (!first && rc)
      first = rc;
  }
  oslab_heap_free(held);
  held = 0;
  if (first)
    blocked = "归还物理页失败，后面的用例无法再核对空闲页数";
  return first;
}

int oslab_elf_course_hold(uint64_t leave, uint64_t *out_free) {
  if (held)
    return -16;
  held = oslab_heap_alloc(OSLAB_JUDGE_POOL_PAGES * sizeof *held, 16);
  if (!held)
    return -12;
  int rc;
  oslab_judge_text("[普通页] 正在清点空闲页。\n");
  while (held_count < OSLAB_JUDGE_POOL_PAGES) {
    uint64_t frame = 0;
    rc = oslab_page_alloc(&frame);
    if (rc)
      break;
    held[held_count++] = frame;
  }
  if (held_count == OSLAB_JUDGE_POOL_PAGES) {
    /* 正好分完最后一页。再要一次，检查分配器是否知道页已用完。 */
    uint64_t extra = 0;
    rc = oslab_page_alloc(&extra);
    if (!rc) {
      int released = oslab_page_free(extra);
      rc = released ? released : -75;
    }
  }
  if (rc != -12) {
    (void)oslab_elf_course_release();
    return rc;
  }
  if (leave > held_count) {
    (void)oslab_elf_course_release();
    return -12;
  }
  for (uint64_t i = 0; i < leave; ++i) {
    rc = oslab_page_free(held[--held_count]);
    if (rc) {
      blocked = "预留空闲页时释放失败，无法继续比较页数";
      (void)oslab_elf_course_release();
      return rc;
    }
  }
  *out_free = leave;
  return 0;
}

int oslab_elf_course_capacity(uint64_t *out) {
  uint64_t unused = 0;
  int rc = oslab_elf_course_hold(0, &unused);
  if (rc)
    return rc;
  *out = held_count;
  return oslab_elf_course_release();
}

int oslab_elf_course_warm(void) {
  void *space = 0;
  int rc = oslab_space_create(&space);
  if (rc)
    return rc;
  return oslab_space_destroy(space);
}

extern void oslab_judge_lab_5_group_loader_testcase(void);
extern void oslab_judge_lab_5_group_recovery_testcase(void);
void oslab_judge_lab_5_testcase(void) {
  oslab_judge_text("[实验五] 先检查能装入的程序和应当拒绝的文件。\n");
  oslab_judge_lab_5_group_loader_testcase();
  oslab_judge_text("[实验五] 再检查内存不足时的处理和代码页的重复使用。\n");
  oslab_judge_lab_5_group_recovery_testcase();
}
