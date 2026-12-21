/* 同时用普通页分配器和 DMA 回调，核对两者看到的可用页数。
 * 第二项用驱动的原始回调执行，只在借用期间尝试提前归还。 */
#include "../graphics-workloads/direct.h"
static const struct oslab_vgpu_dma_ops *ops;
static void *context;
static int setup(void) {
  ops = oslab_dma_ops(&context);
  return ops && ops->allocate && ops->gpa && ops->pin && ops->unpin &&
         ops->release && ops->yield;
}
/* 复用同一片内存很正常，旧租约却必须一直失效。只查询地址，不解引用旧指针。 */
static void check_reuse(const struct oslab_vgpu_lease *old) {
  struct oslab_vgpu_lease current = {0};
  graphics_step("再申请 4097 字节。先拿上一次的租约查地址，再拿新租约查");
  if (!graphics_check("reuse.allocate", oslab_judge_label("reuse.allocate"), 1,
                      ops->allocate(context, 4097, 8192, &current)))
    return;
  uint64_t address = UINT64_MAX;
  graphics_check("reuse.old", oslab_judge_label("reuse.old"), 0,
                 ops->gpa(context, old, 0, 1, &address));
  graphics_check("reuse.output", oslab_judge_label("reuse.output"), 1,
                 address == UINT64_MAX);
  int valid = ops->gpa(context, &current, 0, 1, &address);
  graphics_check("reuse.new", oslab_judge_label("reuse.new"), 1,
                 valid && address == current.gpa);
  graphics_check("reuse.release", oslab_judge_label("reuse.release"), 1,
                 ops->release(context, &current));
}
void graphics_dma_alignment(void) {
  graphics_begin(15);
  graphics_step("申请 4097 字节，对齐到 8192 字节，核对跨页的两个字节");
  uint64_t capacity = graphics_capacity();
  int available = setup();
  if (!ops) {
    oslab_judge_case_incomplete("UNIMPLEMENTED", "没有取得 DMA 回调表");
    return;
  }
  if (!graphics_check("hal.available", oslab_judge_label("hal.available"), oslab_judge_expected("hal.available"), available)) {
    graphics_end();
    return;
  }
  graphics_step("下面四次申请都应失败，2048 也小于一页");
  /* 单独使用二次幂2048，避免仅凭4095无法区分下界检查与二次幂检查。 */
  const size_t sizes[] = {0, SIZE_MAX, 4097, 4096},
               aligns[] = {4096, 4096, 4095, 2048};
  unsigned rejected = 0;
  for (unsigned i = 0; i < 4; ++i) {
    struct oslab_vgpu_lease p = {0};
    int accepted = ops->allocate(context, sizes[i], aligns[i], &p);
    oslab_judge_fact("非法DMA请求字节数", sizes[i]);
    oslab_judge_fact("非法DMA请求对齐", aligns[i]);
    oslab_judge_fact("实际是否接受（0为拒绝）", accepted);
    if (!accepted)
      ++rejected;
    else
      (void)ops->release(context, &p);
  }
  graphics_check("invalid.rejected", oslab_judge_label("invalid.rejected"), oslab_judge_expected("invalid.rejected"), rejected);
  graphics_check("invalid.restored", oslab_judge_label("invalid.restored"), capacity, graphics_capacity());
  struct oslab_vgpu_lease p = {0};
  if (!graphics_check("allocation.success", oslab_judge_label("allocation.success"), oslab_judge_expected("allocation.success"), ops->allocate(context, 4097, 8192, &p))) {
    graphics_end();
    return;
  }
  graphics_check("allocation.bytes", oslab_judge_label("allocation.bytes"), oslab_judge_expected("allocation.bytes"), p.bytes);
  graphics_check("allocation.aligned", oslab_judge_label("allocation.aligned"), oslab_judge_expected("allocation.aligned"), p.gpa % 8192);
  graphics_check("allocation.pages", oslab_judge_label("allocation.pages"), capacity - 2, graphics_capacity());
  unsigned usable = p.cpu != 0 && p.bytes == 4097;
  unsigned zero = usable;
  if (usable)
    for (unsigned i = 0; i < 4097; ++i)
      if (((uint8_t *)p.cpu)[i])
        zero = 0;
  graphics_check("allocation.zero", oslab_judge_label("allocation.zero"), oslab_judge_expected("allocation.zero"), zero);
  if (usable) {
    ((uint8_t *)p.cpu)[4095] = 0xa5;
    ((uint8_t *)p.cpu)[4096] = 0x5a;
  }
  graphics_check("cross.left", oslab_judge_label("cross.left"), oslab_judge_expected("cross.left"), usable ? ((uint8_t *)p.cpu)[4095] : 0);
  graphics_check("cross.right", oslab_judge_label("cross.right"), oslab_judge_expected("cross.right"), usable ? ((uint8_t *)p.cpu)[4096] : 0);
  const size_t offsets[] = {0, 4096, 4097, SIZE_MAX, 0},
               lengths[] = {1, 1, 1, 2, 0};
  unsigned right = 0, untouched = 0;
  for (unsigned i = 0; i < 5; ++i) {
    uint64_t address = UINT64_MAX;
    int ok = ops->gpa(context, &p, offsets[i], lengths[i], &address);
    if (ok == (i < 2) && (i >= 2 || address == p.gpa + offsets[i]))
      ++right;
    if (i >= 2 && address == UINT64_MAX)
      ++untouched;
  }
  graphics_check("gpa.boundaries", oslab_judge_label("gpa.boundaries"), oslab_judge_expected("gpa.boundaries"), right);
  graphics_check("gpa.failure.output", oslab_judge_label("gpa.failure.output"), oslab_judge_expected("gpa.failure.output"), untouched);
  unsigned n = graphics_hold();
  struct oslab_vgpu_lease failed = {0};
  graphics_check("oom.held", oslab_judge_label("oom.held"), capacity - 2, n);
  int accepted = ops->allocate(context, 4096, 4096, &failed);
  graphics_check("oom.reject", oslab_judge_label("oom.reject"), 0, accepted);
  uint64_t pa = 0;
  int rc = oslab_page_alloc(&pa);
  graphics_check("oom.unchanged", oslab_judge_label("oom.unchanged"), -12, rc);
  if (!rc) (void)oslab_page_free(pa);
  if (accepted) (void)ops->release(context, &failed);
  graphics_restore(n);
  struct oslab_vgpu_lease old = p;
  if (graphics_check("allocation.release", oslab_judge_label("allocation.release"), 1,
                     ops->release(context, &p)))
    check_reuse(&old);
  graphics_check("pages.restored", oslab_judge_label("pages.restored"), capacity, graphics_capacity());
  graphics_end();
}
static unsigned pins, unpins, releases, borrow_errors, overlap_errors,
    pending_waits;
static struct oslab_vgpu_lease *borrowed[8];
static bool allocate(void *unused, size_t bytes, size_t alignment,
                     struct oslab_vgpu_lease *out) {
  (void)unused;
  return ops->allocate(context, bytes, alignment, out);
}
static bool pin(void *unused, struct oslab_vgpu_lease *p) {
  (void)unused;
  bool ok = ops->pin(context, p);
  if (!ok)
    return false;
  ++pins;
  for (unsigned i = 0; i < 8; ++i)
    if (!borrowed[i]) {
      borrowed[i] = p;
      break;
    }
  /* 真实HAL已接受设备借用。尝试释放同一活句柄，必须拒绝且仍可用于驱动。
   * 不在设备拥有期间读写CPU数据；地址转换和并行分配不接触借用payload。 */
  if (ops->release(context, p)) {
    ++borrow_errors;
    return false;
  }
  struct oslab_vgpu_lease spare = {0};
  if (ops->allocate(context, 4096, 4096, &spare)) {
    uint64_t size = (p->bytes + 4095) & ~UINT64_C(4095);
    if (!(spare.gpa + 4096 <= p->gpa || p->gpa + size <= spare.gpa))
      ++overlap_errors;
    if (!ops->release(context, &spare))
      ++borrow_errors;
  } else
    ++borrow_errors;
  return true;
}
static void unpin(void *unused, struct oslab_vgpu_lease *p) {
  (void)unused;
  ++unpins;
  for (unsigned i = 0; i < 8; ++i)
    if (borrowed[i] == p)
      borrowed[i] = 0;
  ops->unpin(context, p);
}
static bool gpa(void *unused, const struct oslab_vgpu_lease *p, size_t offset,
                size_t bytes, uint64_t *out) {
  (void)unused;
  return ops->gpa(context, p, offset, bytes, out);
}
static bool release(void *unused, struct oslab_vgpu_lease *p) {
  (void)unused;
  bool ok = ops->release(context, p);
  if (ok)
    ++releases;
  return ok;
}
static void yield_now(void *unused) {
  (void)unused;
  /* 提供的驱动仅在真实设备完成/复位等待时调用此正常HAL yield。
   * 检查还在借用的真实租约；不读取driver私有ring、不伪造完成事件。 */
  unsigned live = 0;
  for (unsigned i = 0; i < 8; ++i)
    if (borrowed[i]) {
      ++live;
      if (ops->release(context, borrowed[i]))
        ++borrow_errors;
    }
  if (live)
    ++pending_waits;
  ops->yield(context);
}
static const struct oslab_vgpu_dma_ops wrapped = {allocate, pin,     unpin,
                                                  gpa,      release, yield_now};
static uint8_t blue[64 * 64 * 4];
void graphics_dma_device(void) {
  graphics_begin(16);
  graphics_step(
      "正常C驱动独占真实GPU，借用期间拒绝释放；两次提交/复位后恢复库存");
  uint64_t capacity = graphics_capacity();
  int available = setup();
  if (!ops) {
    oslab_judge_case_incomplete("UNIMPLEMENTED", "没有取得 DMA 回调表");
    return;
  }
  if (!graphics_check("hal.available", oslab_judge_label("hal.available"), oslab_judge_expected("hal.available"), available)) {
    graphics_end();
    return;
  }
  volatile uint32_t *mmio = 0;
  if (!graphics_check("gpu.open", oslab_judge_label("gpu.open"), oslab_judge_expected("gpu.open"), oslab_gpu_open(&mmio))) {
    graphics_end();
    return;
  }
  pins = unpins = releases = borrow_errors = overlap_errors = pending_waits = 0;
  for (unsigned i = 0; i < 8; ++i)
    borrowed[i] = 0;
  unsigned initialized = 0, presented = 0, stopped = 0;
  for (unsigned i = 0; i < sizeof(blue); i += 4) {
    blue[i] = 255;
    blue[i + 1] = blue[i + 2] = 0;
    blue[i + 3] = 255;
  }
  for (unsigned pass = 0; pass < 2; ++pass) {
    struct oslab_vgpu gpu = {0};
    if (oslab_vgpu_init(&gpu, mmio, &wrapped, 0)) {
      ++initialized;
      if (oslab_vgpu_present(&gpu, blue, sizeof(blue), 64, 64)) {
        ++presented;
        if (!pass)
          graphics_capture("solid-blue", 64, 64);
      }
    }
    if (oslab_vgpu_shutdown(&gpu))
      ++stopped;
    else
      break;
  }
  graphics_check("native.init", oslab_judge_label("native.init"), oslab_judge_expected("native.init"), initialized);
  graphics_check("native.present", oslab_judge_label("native.present"), oslab_judge_expected("native.present"), presented);
  graphics_check("native.stop", oslab_judge_label("native.stop"), oslab_judge_expected("native.stop"), stopped);
  graphics_check("native.pending", oslab_judge_label("native.pending"), oslab_judge_expected("native.pending"), pending_waits > 0);
  graphics_check("native.pins", oslab_judge_label("native.pins"), oslab_judge_expected("native.pins"), pins > 0);
  graphics_check("native.unpins", oslab_judge_label("native.unpins"), pins, unpins);
  graphics_check("native.releases", oslab_judge_label("native.releases"), oslab_judge_expected("native.releases"), releases >= 8);
  graphics_check("native.borrow.reject", oslab_judge_label("native.borrow.reject"), oslab_judge_expected("native.borrow.reject"), borrow_errors);
  graphics_check("native.nonoverlap", oslab_judge_label("native.nonoverlap"), oslab_judge_expected("native.nonoverlap"), overlap_errors);
  graphics_check("gpu.close", oslab_judge_label("gpu.close"), oslab_judge_expected("gpu.close"), oslab_gpu_close(mmio));
  graphics_check("native.restored", oslab_judge_label("native.restored"), capacity, graphics_capacity());
  /* 不把上面的S驱动当作正式U提交：下面使用真实syscall服务与独立U程序，
   * 首次在同普通页库存为零时失败，恢复后重试并验证源缓冲借用已经结束。 */
  graphics_step(
      "同一U进程先承受真实零库存OOM，再恢复并正常提交；返回后源缓冲改红");
  if (graphics_check("display.start", oslab_judge_label("display.start"), oslab_judge_expected("display.start"), oslab_display_start())) {
    struct graphics_task task;
    struct graphics_result r = {0};
    if (graphics_check("task.create", oslab_judge_label("task.create"), oslab_judge_expected("task.create"), graphics_create(&task, 8))) {
      unsigned n = graphics_hold();
      while (r.phase < 1) {
        if (oslab_task_run_once() != 0)
          break;
        if (graphics_read(&task, &r) != 0)
          break;
      }
      graphics_check("user.oom.return", oslab_judge_label("user.oom.return"), oslab_judge_expected("user.oom.return"), r.returned);
      graphics_check("user.oom.errno", oslab_judge_label("user.oom.errno"), oslab_judge_expected("user.oom.errno"), r.error);
      uint64_t pa = 0;
      graphics_check("user.oom.unchanged", oslab_judge_label("user.oom.unchanged"), oslab_judge_expected("user.oom.unchanged"), oslab_page_alloc(&pa));
      graphics_restore(n);
      graphics_check("input.finish", oslab_judge_label("input.finish"), oslab_judge_expected("input.finish"), graphics_command(&task, 1));
      graphics_check("task.run", oslab_judge_label("task.run"), oslab_judge_expected("task.run"), oslab_task_run());
      graphics_check("result.copy", oslab_judge_label("result.copy"), 0, graphics_read(&task, &r));
      graphics_check("user.submit", oslab_judge_label("user.submit"), oslab_judge_expected("user.submit"), r.returned);
      graphics_check("user.source.red", oslab_judge_label("user.source.red"), oslab_judge_expected("user.source.red"), r.unchanged);
      graphics_capture("solid-blue", 64, 64);
      graphics_join(&task);
    }
    graphics_check("display.stop", oslab_judge_label("display.stop"), oslab_judge_expected("display.stop"), oslab_display_stop());
  }
  graphics_check("pages.restored", oslab_judge_label("pages.restored"), capacity, graphics_capacity());
  graphics_end();
}
