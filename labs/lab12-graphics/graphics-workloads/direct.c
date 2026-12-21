/* S 态通过任务接口分批运行用户程序。每批键盘输入和每次截屏都等运行工具确认。 */
#include "direct.h"
#include "graphics_inputs.h"
#define POOL OSLAB_JUDGE_POOL_PAGES
static uint64_t held[POOL + 1];
static int unimplemented, ack_error;
static uint8_t elf[1024 * 1024];
static const char *ids[] = {"graphics.frame.invalid-format",
                            "graphics.frame.short-length",
                            "graphics.frame.long-length",
                            "graphics.frame.zero-width",
                            "graphics.frame.zero-height",
                            "graphics.frame.width-over-max",
                            "graphics.frame.height-over-max",
                            "graphics.frame.unmapped-range",
                            "graphics.frame.solid-copy",
                            "graphics.frame.checkerboard",
                            "graphics.frame.minimum",
                            "graphics.frame.maximum-border",
                            "graphics.input.empty",
                            "graphics.input.keyboard-a-press-release",
                            "graphics.input.overflow-recover",
                            "graphics.dma.alignment-translation-oom",
                            "graphics.dma.device-completion-reuse",
                            "graphics.mgba.rom-load-display-input"};
void graphics_step(const char *s) {
  oslab_judge_text("[图形] ");
  oslab_judge_text(s);
  oslab_judge_text("\n");
}
int graphics_check(const char *id, const char *label, int64_t expected,
                   int64_t actual) {
  if (actual == -38)
    unimplemented = 1;
  return oslab_judge_check_i64(id, label, expected, actual);
}
static int measure(const char *id, int64_t actual) {
  return graphics_check(id, oslab_judge_label(id), oslab_judge_expected(id),
                        actual);
}

void graphics_begin(unsigned n) {
  unimplemented = 0;
  ack_error = 0;
  const char *group = n < 8    ? "frame-boundaries"
                      : n < 15 ? "graphics-workloads"
                      : n < 17 ? "dma"
                               : "mgba";
  oslab_judge_case_begin(12, group, ids[n], NULL, "default", "main");
}
void graphics_end(void) {
  measure("transport.acks", ack_error);
  if (unimplemented)
    oslab_judge_case_incomplete("UNIMPLEMENTED",
                                "图形或任务接口返回了 -ENOSYS");
  else
    oslab_judge_case_end();
}
unsigned graphics_hold(void) {
  unsigned n = 0;
  uint64_t pa = 0;
  while (n <= POOL && oslab_page_alloc(&pa) == 0)
    held[n++] = pa;
  return n;
}
void graphics_restore(unsigned n) {
  while (n)
    (void)oslab_page_free(held[--n]);
}
uint64_t graphics_capacity(void) {
  unsigned n = graphics_hold();
  graphics_restore(n);
  return n;
}
void graphics_capture(const char *pattern, unsigned w, unsigned h) {
  oslab_judge_capture(pattern, w, h);
  /* 任一次确认不符都记到本用例的 transport.acks。 */
  int32_t value;
  while ((value = oslab_uart_try_get()) < 0)
    __asm__ volatile("nop");
  if (value != 'C')
    ack_error = 1;
}
static void key(unsigned down, unsigned pairs) {
  oslab_judge_input_key(30, down, pairs);
  int32_t value;
  while ((value = oslab_uart_try_get()) < 0)
    __asm__ volatile("nop");
  if (value != 'K')
    ack_error = 1;
}
int graphics_create(struct graphics_task *task, unsigned mode) {
  *task = (struct graphics_task){0};
  int64_t size = oslab_course_input_copy(
      "lab12-graphics/graphics-workloads/inputs/images/direct.elf", elf,
      sizeof(elf));
  if (size <= 0)
    return size < 0 ? (int)size : -5;
  char number[3] = {0};
  if (mode >= 10) {
    number[0] = '1';
    number[1] = '0' + mode - 10;
  } else
    number[0] = '0' + mode;
  struct oslab_argument args[] = {
      {(const uint8_t *)"graphics", 8},
      {(const uint8_t *)number, mode >= 10 ? 2 : 1}};
  int rc = oslab_task_create_args(elf, size, 2, args, &task->id);
  if (rc)
    return rc;
  task->result = GRAPHICS_RESULT_DIRECT;
  return oslab_task_address_space(task->id, &task->space);
}
int graphics_read(struct graphics_task *t, struct graphics_result *r) {
  int64_t rc = oslab_space_copy_in(t->space, r, t->result, sizeof(*r));
  return rc < 0 ? (int)rc : rc == (int64_t)sizeof(*r) ? 0 : -5;
}
int graphics_command(struct graphics_task *t, uint64_t value) {
  int64_t rc = oslab_space_copy_out(
      t->space, t->result + offsetof(struct graphics_result, command), &value,
      8);
  return rc < 0 ? (int)rc : rc == 8 ? 0 : -5;
}
void graphics_join(struct graphics_task *t) {
  int32_t status = -1;
  uint32_t reason = 0;
  measure("task.join", oslab_task_join(t->id, &status, &reason));
  measure("task.status", status);
  measure("task.reason", reason);
}
static int until(struct graphics_task *, struct graphics_result *, unsigned);

static void small_frames(struct graphics_task *task) {
  struct graphics_result r = {0};
  /* 用户程序停在两次提交之间。下一次提交必须等上一次截屏完成。 */
  int rc = until(task, &r, 1);
  if (!rc) {
    graphics_capture("purple", 16, 16);
    rc = graphics_command(task, 1);
  }
  if (!rc)
    rc = until(task, &r, 2);
  if (!rc)
    graphics_capture("columns", 16, 20);
  int resume = graphics_command(task, 2);
  graphics_check("resize.progress", oslab_judge_label("resize.progress"), 0,
                 rc ? rc : resume);
}

void graphics_display(unsigned n) {
  graphics_begin(n);
  graphics_step("记下可用页数，启动显示，为这一项创建用户任务");
  uint64_t capacity = graphics_capacity();
  if (!measure("display.start", oslab_display_start())) {
    graphics_end();
    return;
  }
  struct graphics_task task;
  struct graphics_result result = {0};
  unsigned mode = n < 8 ? n + 10 : n - 8;
  if (measure("task.create", graphics_create(&task, mode))) {
    if (n == 10)
      small_frames(&task);
    measure("task.run", oslab_task_run());
    graphics_check("result.copy", oslab_judge_label("result.copy"), 0,
                   graphics_read(&task, &result));
    graphics_check("submit.return", oslab_judge_label("submit.return"),
                   n < 8 ? -1 : 0, result.returned);
    if (result.returned == -1 && result.error == 38)
      unimplemented = 1;
    graphics_check("submit.errno", oslab_judge_label("submit.errno"),
                   n < 8 ? (n == 7 ? 14 : 22) : 0, result.error);
    measure("user.complete", result.phase);
    if (n == 7) {
      graphics_check("original.return", oslab_judge_label("original.return"), 0,
                     result.original);
      graphics_check("cross.return", oslab_judge_label("cross.return"), -14,
                     result.partial);
      graphics_check("wrapped.return", oslab_judge_label("wrapped.return"), -75,
                     result.wrapped);
      graphics_step("三次提交失败后，屏幕仍应保留先前的蓝色画面");
      graphics_capture("solid-blue", 64, 64);
    }
    if (n == 10) {
      graphics_check("narrow.return", oslab_judge_label("narrow.return"), 0,
                     result.narrow);
      graphics_check("short.return", oslab_judge_label("short.return"), 0,
                     result.short_frame);
      graphics_capture("rows", 20, 16);
    }
    if (n == 8)
      measure("source.red", result.unchanged);
    if (n == 8 || n == 9 || n == 11) {
      graphics_step("提交完成，逐像素核对显示结果");
      if (n == 11)
        graphics_capture("edge-border", 1280, 720);
      else
        graphics_capture(n == 8 ? "solid-blue" : "checkerboard-8", 64, 64);
    }
    graphics_join(&task);
  }
  measure("display.stop", oslab_display_stop());
  graphics_check("pages.restored", oslab_judge_label("pages.restored"),
                 capacity, graphics_capacity());
  graphics_end();
}
static int read_event(const struct graphics_result *r, unsigned n,
                      unsigned type, unsigned code, int value, unsigned source,
                      unsigned flags) {
  const uint8_t *p = (const uint8_t *)&r->data[2 * n];
  unsigned t = p[0] | p[1] << 8, c = p[2] | p[3] << 8;
  int v = (int)((uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 |
                (uint32_t)p[7] << 24);
  unsigned s = p[8] | p[9] << 8, f = p[10] | p[11] << 8;
  return t == type && c == code && v == value && s == source && f == flags;
}
static uint32_t sequence(const struct graphics_result *r, unsigned n) {
  return (uint32_t)(r->data[2 * n + 1] >> 32);
}
static int key_update(const struct graphics_result *r, unsigned at, int down) {
  return read_event(r, at, 1, 30, down, 1, 0) &&
         read_event(r, at + 1, 0, 0, 0, 1, 0);
}

/* 序号允许从 UINT32_MAX 回到 0。 */
static int consecutive(const struct graphics_result *r, unsigned count) {
  for (unsigned i = 1; i < count; ++i)
    if (sequence(r, i) != sequence(r, i - 1) + 1u)
      return 0;
  return 1;
}

static int pair(const struct graphics_result *r) {
  return r->count == 4 && key_update(r, 0, 1) && key_update(r, 2, 0) &&
         consecutive(r, 4);
}
static uint64_t ticks(void) {
  uint64_t value;
  __asm__ volatile("rdtime %0" : "=r"(value));
  return value;
}

/* 任务若提前退出，run_once 仍可能一直返回 0。连续十秒没有进展就报告失败。
 * mGBA 每完成一帧重计等待时间，主机绘制其余帧的耗时不累计。 */
static int advance(struct graphics_task *t, struct graphics_result *r,
                   unsigned phase, unsigned frames) {
  uint64_t start = ticks();
  for (;;) {
    uint64_t previous = r->calls;
    int rc = oslab_task_run_once();
    if (rc)
      return rc;
    rc = graphics_read(t, r);
    if (rc)
      return rc;
    if (frames && r->returned < 0)
      return -5;
    if (frames ? r->calls >= frames : r->phase >= phase)
      return 0;
    if (frames && r->calls > previous)
      start = ticks();
    if (ticks() - start >= 10 * 10000000ull)
      return -110;
  }
}

static int until(struct graphics_task *t, struct graphics_result *r,
                 unsigned phase) {
  return advance(t, r, phase, 0);
}

/* 先让用户程序收完一批，再发下一批。最多同时向设备提交 16 条记录，
 * 即便学生只在 input_read 中轮询键盘，设备队列也有足够的空描述符。 */
static int fill_input(struct graphics_task *task, struct graphics_result *r) {
  for (unsigned round = 1; round <= 5; ++round) {
    key(1, round == 5 ? 0 : 4);
    int rc = graphics_command(task, round);
    if (rc)
      return rc;
    rc = until(task, r, round);
    if (rc)
      return rc;
  }
  return 0;
}

static void overflow(struct graphics_task *task) {
  struct graphics_result r = {0};
  graphics_step("给一条容量，先送 16 次按键，再按住 A");
  measure("overflow.run", fill_input(task, &r));
  measure("overflow.early", r.early);
  measure("overflow.marker", r.returned);
  int32_t lost = r.count == 1 ? (int32_t)(r.data[0] >> 32) : 0;
  measure("overflow.dropped", lost);
  measure("overflow.fields",
          r.count == 1 && read_event(&r, 0, 65535, 1, lost, 0, 1));
  uint32_t last = sequence(&r, 0);

  graphics_step("松开刚才的 A，再按一次。应当读回三组，共六条记录");
  key(0, 0);
  key(1, 1);
  measure("input.finish", graphics_command(task, 6));
  measure("task.run", oslab_task_run());
  measure("result.copy", graphics_read(task, &r));
  measure("recovery.records", r.count);
  measure("recovery.fields", r.count == 6 && key_update(&r, 0, 0) &&
                                 key_update(&r, 2, 1) && key_update(&r, 4, 0));
  measure("recovery.after",
          r.count == 6 && sequence(&r, 0) == last + 1u && consecutive(&r, 6));
}

static void input_case(unsigned n) {
  graphics_begin(n);
  graphics_step("启动读取程序，按键由运行工具发给 QEMU 键盘");
  uint64_t capacity = graphics_capacity();
  struct graphics_task task, peer;
  struct graphics_result r = {0}, other = {0};
  unsigned mode = n == 12 ? 4 : n == 13 ? 5 : 6;
  if (!measure("task.create", graphics_create(&task, mode))) {
    graphics_end();
    return;
  }
  if (n == 12) {
    if (!measure("peer.create", graphics_create(&peer, 7))) {
      if (!graphics_command(&task, 1))
        graphics_join(&task);
      graphics_end();
      return;
    }
    graphics_step("暂不按键，等另一个任务完成 32 次短睡眠");
    measure("peer.run", until(&peer, &other, 2));
    graphics_check("result.copy", oslab_judge_label("result.copy"), 0,
                   graphics_read(&task, &r));
    graphics_check("empty.bad_address", oslab_judge_label("empty.bad_address"),
                   0, r.empty_bad_address);
    graphics_check("capacity.zero", oslab_judge_label("capacity.zero"), -22,
                   r.capacity_zero);
    graphics_check("capacity.large", oslab_judge_label("capacity.large"), -22,
                   r.capacity_large);
    graphics_check("capacity.overflow", oslab_judge_label("capacity.overflow"),
                   -75, r.capacity_overflow);
    graphics_check("flags.invalid", oslab_judge_label("flags.invalid"), -22,
                   r.flags);
    measure("empty.waiting", r.phase);
    measure("empty.polled", r.calls > 0);
    measure("empty.return", r.returned);
    measure("empty.untouched", r.unchanged);
    measure("peer.progress", other.calls);
    measure("input.finish", graphics_command(&task, 1));
    measure("task.run", oslab_task_run());
    int32_t status = -1;
    uint32_t reason = 0;
    measure("peer.join", oslab_task_join(peer.id, &status, &reason));
    measure("peer.status", status);
    measure("peer.reason", reason);
  } else if (n == 13) {
    graphics_step("按下并松开 A，先试两个写不下的地址，再用正确地址读回");
    key(1, 1);
    measure("task.run", oslab_task_run());
    graphics_check("result.copy", oslab_judge_label("result.copy"), 0,
                   graphics_read(&task, &r));
    graphics_check("key.range", oslab_judge_label("key.range"), -14,
                   r.key_range);
    graphics_check("key.untouched", oslab_judge_label("key.untouched"), 1,
                   r.key_sentinel);
    graphics_check("key.wrapped", oslab_judge_label("key.wrapped"), -75,
                   r.key_wrapped);
    graphics_check("key.one", oslab_judge_label("key.one"), 0, r.key_one);
    graphics_check("key.three", oslab_judge_label("key.three"), 2, r.key_three);
    measure("key.records", r.count);
    measure("key.fields", pair(&r));
  } else {
    overflow(&task);
  }
  graphics_join(&task);
  graphics_check("pages.restored", oslab_judge_label("pages.restored"),
                 capacity, graphics_capacity());
  graphics_end();
}
static uint8_t mgba_filesystem[GRAPHICS_MGBA_FIXTURE_BYTES];
static void mgba_case(void) {
  graphics_begin(17);
  graphics_step("启动 mGBA。第 16 帧应为蓝色，按住 A 变红，松开后恢复蓝色");
  uint64_t capacity = graphics_capacity();
  if (!measure("display.start", oslab_display_start())) {
    graphics_end();
    return;
  }
  int64_t filesystem_bytes = oslab_course_input_copy(
      "lab12-graphics/graphics-workloads/inputs/mgba-course.img",
      mgba_filesystem, sizeof mgba_filesystem);
  graphics_check("rom.input.bytes", oslab_judge_label("rom.input.bytes"),
                 sizeof mgba_filesystem, filesystem_bytes);
  int mounted = filesystem_bytes == sizeof mgba_filesystem &&
                measure("rom.fs.mount",
                        oslab_minifs_mount(mgba_filesystem, filesystem_bytes));
  if (!mounted) {
    measure("display.stop", oslab_display_stop());
    oslab_judge_case_incomplete("FAIL", "无法挂载测试 ROM 所在的 MiniFS 镜像");
    return;
  }
  int64_t size = oslab_course_input_copy(
      "lab12-graphics/graphics-workloads/inputs/mgba/mgba.elf", elf,
      sizeof(elf));
  struct graphics_task task = {0};
  struct graphics_result r = {0};
  struct oslab_argument args[] = {{(const uint8_t *)"mgba", 4},
                                     {(const uint8_t *)"course-test.gba", 15},
                                     {(const uint8_t *)"--frames", 8},
                                     {(const uint8_t *)"50", 2}};
  int create =
      size <= 0 ? -5 : oslab_task_create_args(elf, size, 4, args, &task.id);
  if (measure("task.create", create)) {
    task.result = GRAPHICS_RESULT_MGBA;
    int active =
        measure("task.space", oslab_task_address_space(task.id, &task.space));
    for (unsigned phase = 0; phase < 3; ++phase) {
      if (phase)
        key(phase == 1, 0);
      unsigned target = phase * 16 + 16;
      if (active && advance(&task, &r, 0, target) != 0)
        active = 0;
      const char *calls[] = {"rom.frames.blue", "rom.frames.red",
                             "rom.frames.released"};
      const char *returns[] = {"submit.blue", "submit.red", "submit.released"};
      measure(calls[phase], r.calls);
      measure(returns[phase], r.returned);
      graphics_capture(phase == 1 ? "solid-red" : "solid-blue", 240, 160);
    }
    measure("task.run", oslab_task_run());
    graphics_check("result.copy", oslab_judge_label("result.copy"), 0,
                   graphics_read(&task, &r));
    measure("rom.frames.total", r.calls);
    graphics_join(&task);
  }
  measure("display.stop", oslab_display_stop());
  measure("rom.fs.unmount", oslab_minifs_unmount());
  graphics_check("pages.restored", oslab_judge_label("pages.restored"),
                 capacity, graphics_capacity());
  graphics_end();
}

void oslab_judge_lab_12_case_graphics_frame_invalid_format_testcase(void) {
  graphics_display(0);
}

void oslab_judge_lab_12_case_graphics_frame_short_length_testcase(void) {
  graphics_display(1);
}

void oslab_judge_lab_12_case_graphics_frame_long_length_testcase(void) {
  graphics_display(2);
}

void oslab_judge_lab_12_case_graphics_frame_zero_width_testcase(void) {
  graphics_display(3);
}

void oslab_judge_lab_12_case_graphics_frame_zero_height_testcase(void) {
  graphics_display(4);
}

void oslab_judge_lab_12_case_graphics_frame_width_over_max_testcase(void) {
  graphics_display(5);
}

void oslab_judge_lab_12_case_graphics_frame_height_over_max_testcase(void) {
  graphics_display(6);
}

void oslab_judge_lab_12_case_graphics_frame_unmapped_range_testcase(void) {
  graphics_display(7);
}

void oslab_judge_lab_12_case_graphics_frame_solid_copy_testcase(void) {
  graphics_display(8);
}

void oslab_judge_lab_12_case_graphics_frame_checkerboard_testcase(void) {
  graphics_display(9);
}

void oslab_judge_lab_12_case_graphics_frame_minimum_testcase(void) {
  graphics_display(10);
}

void oslab_judge_lab_12_case_graphics_frame_maximum_border_testcase(void) {
  graphics_display(11);
}

void oslab_judge_lab_12_case_graphics_input_empty_testcase(void) {
  input_case(12);
}

void oslab_judge_lab_12_case_graphics_input_keyboard_a_press_release_testcase(
    void) {
  input_case(13);
}

void oslab_judge_lab_12_case_graphics_input_overflow_recover_testcase(void) {
  input_case(14);
}

void oslab_judge_lab_12_case_graphics_dma_alignment_translation_oom_testcase(
    void) {
  graphics_dma_alignment();
}

void oslab_judge_lab_12_case_graphics_dma_device_completion_reuse_testcase(
    void) {
  graphics_dma_device();
}

void oslab_judge_lab_12_case_graphics_mgba_rom_load_display_input_testcase(
    void) {
  mgba_case();
}

void oslab_judge_lab_12_group_frame_boundaries_testcase(void) {
  oslab_judge_lab_12_case_graphics_frame_invalid_format_testcase();
  oslab_judge_lab_12_case_graphics_frame_short_length_testcase();
  oslab_judge_lab_12_case_graphics_frame_long_length_testcase();
  oslab_judge_lab_12_case_graphics_frame_zero_width_testcase();
  oslab_judge_lab_12_case_graphics_frame_zero_height_testcase();
  oslab_judge_lab_12_case_graphics_frame_width_over_max_testcase();
  oslab_judge_lab_12_case_graphics_frame_height_over_max_testcase();
  oslab_judge_lab_12_case_graphics_frame_unmapped_range_testcase();
}

void oslab_judge_lab_12_group_graphics_workloads_testcase(void) {
  oslab_judge_lab_12_case_graphics_frame_solid_copy_testcase();
  oslab_judge_lab_12_case_graphics_frame_checkerboard_testcase();
  oslab_judge_lab_12_case_graphics_frame_minimum_testcase();
  oslab_judge_lab_12_case_graphics_frame_maximum_border_testcase();
  oslab_judge_lab_12_case_graphics_input_empty_testcase();
  oslab_judge_lab_12_case_graphics_input_keyboard_a_press_release_testcase();
  oslab_judge_lab_12_case_graphics_input_overflow_recover_testcase();
}

void oslab_judge_lab_12_group_dma_testcase(void) {
  oslab_judge_lab_12_case_graphics_dma_alignment_translation_oom_testcase();
  oslab_judge_lab_12_case_graphics_dma_device_completion_reuse_testcase();
}

void oslab_judge_lab_12_group_mgba_testcase(void) {
  oslab_judge_lab_12_case_graphics_mgba_rom_load_display_input_testcase();
}

void oslab_judge_lab_12_testcase(void) {
  oslab_judge_text(
      "[实验十二] 依次检查 DMA、帧参数、画面与键盘，最后运行 mGBA\n");
  oslab_judge_lab_12_group_dma_testcase();
  oslab_judge_lab_12_group_frame_boundaries_testcase();
  oslab_judge_lab_12_group_graphics_workloads_testcase();
  oslab_judge_lab_12_group_mgba_testcase();
  oslab_judge_text("[实验十二] 18 个用例运行结束\n");
}
