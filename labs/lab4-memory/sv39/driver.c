/* 我们只拿到地址空间的句柄。要知道一条映射有没有生效，就让用户程序去读、写或取指。
 * 每个用例都先记下可分配的页数，销毁空间后再数一次。 */
#include "../../support/judge/protocol.h"
#include "memory.h"
#include <oslab/core-services.h>
#include <stddef.h>
extern void oslab_judge_core_services_stop(const char *reason);
#define PAGE UINT64_C(0x20000)
#define OTHER UINT64_C(0x30000)
#define CODE UINT64_C(0x10000)
#define STACK UINT64_C(0x50000)
#define RESULT UINT64_C(0x60000)
#define RW (OSLAB_MEM_READ | OSLAB_MEM_WRITE | OSLAB_MEM_USER)
#define RO (OSLAB_MEM_READ | OSLAB_MEM_USER)
#define RX (OSLAB_MEM_READ | OSLAB_MEM_EXEC | OSLAB_MEM_USER)
#define POOL OSLAB_JUDGE_POOL_PAGES
extern const unsigned char oslab_mem_probe_start[], oslab_mem_probe_end[],
    oslab_mem_read_page[], oslab_mem_read_other[], oslab_mem_read_next[],
    oslab_mem_read_kernel[], oslab_mem_store_page[], oslab_mem_write_page[],
    oslab_mem_execute_page[], oslab_mem_nx_payload[],
    oslab_mem_nx_payload_end[];
static uint64_t held[POOL];
static uint8_t seen[POOL];
static unsigned unimplemented;
/* 若内核释放了仍有映射的页，之后不能再借这个空间做测试。 */
static const char *ownership_failure;
static const char *ids[] = {"vm.permissions", "vm.isolation", "vm.revoke",
                            "vm.destroy",     "vm.rollback",  "vm.bad-pointer"};
static int compare(const char *id, int64_t expected, int64_t actual) {
  if (actual == -38)
    unimplemented = 1;
  return oslab_judge_check_i64(id, oslab_judge_label(id), expected, actual);
}

static int check(const char *id, int64_t actual) {
  return compare(id, oslab_judge_expected(id), actual);
}

static void step(const char *message) {
  oslab_judge_text("[Sv39] ");
  oslab_judge_text(message);
  oslab_judge_text("\n");
}

static int map_backing(void *space, uint64_t va, uint64_t flags,
                       uint64_t *mapped) {
  uint64_t pa = 0;
  int32_t status = oslab_page_alloc(&pa);
  if (status)
    return status;
  status = oslab_space_map(space, va, pa, flags);
  if (status)
    oslab_page_free(pa);
  else if (mapped)
    *mapped = pa;
  return status;
}

static int map(void *space, uint64_t va, uint64_t flags) {
  return map_backing(space, va, flags, NULL);
}

static int remap(void *space, uint64_t va, uint64_t flags) {
  uint64_t pa = 0;
  int32_t status = oslab_space_unmap(space, va, &pa);
  if (status)
    return status;
  status = oslab_space_map(space, va, pa, flags);
  if (status)
    oslab_page_free(pa);
  return status;
}

static int prepare(void **space) {
  int32_t status = oslab_space_create(space);
  if (status)
    return status;
  if ((status = map(*space, CODE, RW)) || (status = map(*space, STACK, RW)) ||
      (status = map(*space, RESULT, RW)))
    return status;
  uint64_t size = (uint64_t)(oslab_mem_probe_end - oslab_mem_probe_start);
  if (oslab_space_copy_out(*space, CODE, oslab_mem_probe_start, size) !=
      (int64_t)size)
    return -5;
  if ((status = remap(*space, CODE, RX)))
    return status;
  __asm__ volatile("fence.i" ::: "memory");
  return 0;
}

static int seed(void *space, uint64_t va, unsigned char value, uint64_t flags) {
  int32_t status = map(space, va, RW);
  if (status)
    return status;
  if (oslab_space_copy_out(space, va, &value, 1) != 1)
    return -5;
  return flags == RW ? 0 : remap(space, va, flags);
}

static unsigned retain(uint64_t pa) {
  if (pa < OSLAB_JUDGE_POOL_START || pa >= OSLAB_JUDGE_RAM_END || (pa & 4095))
    return 0;
  unsigned i = (unsigned)((pa - OSLAB_JUDGE_POOL_START) / 4096);
  if (seen[i])
    return 0;
  seen[i] = 1;
  return 1;
}
/* held 的前 reserved 项是本轮暂不归还的页。只在空余位置登记新拿到的页。 */
static int32_t take_remaining(unsigned reserved, unsigned *count) {
  *count = reserved;
  for (unsigned i = 0; i < POOL; ++i)
    seen[i] = 0;
  for (unsigned i = 0; i < reserved; ++i)
    if (!retain(held[i]))
      return -5;
  for (;;) {
    uint64_t pa = 0;
    int32_t status = oslab_page_alloc(&pa);
    if (status)
      return status;
    if (*count == POOL || !retain(pa))
      return -5;
    held[(*count)++] = pa;
  }
}

static unsigned release_pages(uint64_t *pages, unsigned count) {
  unsigned released = 0;
  for (unsigned i = 0; i < count; ++i)
    if (oslab_page_free(pages[i]) == 0)
      ++released;
  return released;
}

static int64_t capacity_with_held(unsigned reserved) {
  unsigned n;
  int32_t status = take_remaining(reserved, &n);
  unsigned acquired = n - reserved;
  if (release_pages(held + reserved, acquired) != acquired)
    return -5;
  return status == -12 ? (int64_t)acquired : status;
}

static int64_t capacity(void) { return capacity_with_held(0); }

static int probe_check(const char *tag, const char *suffix, int64_t actual) {
  char id[64];
  unsigned n = 0;
  while (*tag && n < 40)
    id[n++] = *tag++;
  id[n++] = '.';
  while (*suffix && n < 63)
    id[n++] = *suffix++;
  id[n] = 0;
  return check(id, actual);
}

/* 用户程序先写 entered，成功访问后再写 complete。只看 -14
 * 不能判断它在哪里出错。 */
static void probe(void *space, const unsigned char *entry, const char *tag) {
  struct {
    uint64_t entered, complete, value;
  } result = {0, 0, 0};
  struct oslab_user_result terminal = {-99, 99};
  int seeded =
      probe_check(tag, "seed",
                  oslab_space_copy_out(space, RESULT, &result, sizeof(result)));
  int active = probe_check(tag, "activate", oslab_space_activate(space));
  int32_t status = -99;
  if (seeded && active)
    status = oslab_space_execute(
        space, CODE + (uint64_t)(entry - oslab_mem_probe_start), STACK + 4096,
        &terminal);
  probe_check(tag, "execute", status);
  probe_check(tag, "reason", terminal.reason);
  probe_check(tag, "status", terminal.status);
  probe_check(tag, "copy",
              oslab_space_copy_in(space, &result, RESULT, sizeof(result)));
  probe_check(tag, "entered", result.entered);
  probe_check(tag, "complete", result.complete);
  probe_check(tag, "value", result.value);
}

static uint64_t word(const unsigned char *v) {
  return (uint64_t)v[0] | ((uint64_t)v[1] << 8) | ((uint64_t)v[2] << 16) |
         ((uint64_t)v[3] << 24);
}

static void run_case(unsigned index) {
  unimplemented = 0;
  oslab_judge_case_begin(4, "sv39", ids[index], 0, "default", "main");
  if (ownership_failure) {
    oslab_judge_case_incomplete("PREREQUISITE", ownership_failure);
    return;
  }
  void *a = NULL, *b = NULL;
  struct oslab_mapping qa = {0}, qb = {0};
  int64_t baseline = -1;
  /* 首次创建空间时，内核可能才开始分配共享页表。等它完成后再计数。 */
  if (!check("fixture.create", oslab_space_create(&a)))
    goto finish;
  if (!check("fixture.destroy", oslab_space_destroy(a)))
    goto finish;
  a = NULL;
  baseline = capacity();
  check("capacity.positive", baseline > 0);
  if (baseline <= 0)
    goto finish;
  /* 最后一项只在内核里试复制。此时还没写进入用户态的代码也能单独检查。 */
  int32_t created = index == 5 ? oslab_space_create(&a) : prepare(&a);
  if (!check("fixture.prepare", created))
    goto finish;
  if (index == 0) {
    step("让用户把 65 改成 66，再把这页改为只读，分别试读、写和取指。");
    uint64_t pa = 0;
    int32_t rc = map_backing(a, PAGE, RW, &pa);
    unsigned char initial = 65;
    if (!rc && oslab_space_copy_out(a, PAGE, &initial, 1) != 1)
      rc = -5;
    if (!check("ro.seed", rc))
      goto finish;
    probe(a, oslab_mem_write_page, "write");
    check("ro.remap", remap(a, PAGE, RO));
    check("ro.lookup", oslab_space_lookup(a, PAGE + 7, &qa));
    check("ro.offset", qa.physical & 4095);
    compare("ro.address", pa + 7, qa.physical);
    check("ro.flags", qa.permissions);
    check("ro.size", qa.page_bytes);
    probe(a, oslab_mem_read_page, "read");
    probe(a, oslab_mem_store_page, "store");
    unsigned char byte = 0;
    check("ro.copy", oslab_space_copy_in(a, &byte, PAGE, 1));
    check("ro.unchanged", byte);
    check("nx.writable", remap(a, PAGE, RW));
    uint64_t length =
        (uint64_t)(oslab_mem_nx_payload_end - oslab_mem_nx_payload);
    compare("nx.copy", length,
            oslab_space_copy_out(a, PAGE, oslab_mem_nx_payload, length));
    check("nx.readonly", remap(a, PAGE, RO));
    __asm__ volatile("fence.i" ::: "memory");
    probe(a, oslab_mem_execute_page, "execute");
  } else if (index == 1) {
    step("在 A、B 的同一个地址分别读取 65、66，再试读别的空间和内核的页。");
    if (!check("b.prepare", prepare(&b)))
      goto finish;
    check("a.seed", seed(a, PAGE, 0x41, RW));
    check("b.seed", seed(b, PAGE, 0x42, RW));
    check("peer.map", seed(a, OTHER, 0x41, RW));
    check("a.lookup", oslab_space_lookup(a, PAGE, &qa));
    check("b.lookup", oslab_space_lookup(b, PAGE, &qb));
    check("backing.distinct", qa.physical != qb.physical);
    probe(a, oslab_mem_read_page, "a.read");
    probe(b, oslab_mem_read_page, "b.read");
    probe(b, oslab_mem_read_other, "peer");
    probe(a, oslab_mem_read_kernel, "kernel");
  } else if (index == 2) {
    step("先试着归还仍在映射的页。让用户读过这页，撤销映射后再读一次。");
    uint64_t backing = 0;
    int32_t seeded = map_backing(a, PAGE, RW, &backing);
    unsigned char byte = 0x41;
    if (!seeded && oslab_space_copy_out(a, PAGE, &byte, 1) != 1)
      seeded = -5;
    if (!check("old.seed", seeded))
      goto finish;
    int32_t freed = oslab_page_free(backing);
    check("mapped.free.refused", freed);
    if (freed >= 0) {
      ownership_failure = "内核允许归还仍在映射的页，请修正后重启";
      oslab_judge_core_services_stop(ownership_failure);
      step("页可能已经交给了别的调用者。切回启动页表，停止访问这个空间。");
      check("cleanup.deactivate", oslab_space_activate(NULL));
      oslab_judge_case_end();
      return;
    }
    /* 让同一个根页表经历第一次读、撤销和第二次读。 */
    probe(a, oslab_mem_read_page, "warm");
    uint64_t old = 0;
    check("old.unmap", oslab_space_unmap(a, PAGE, &old));
    compare("old.address", backing, old);
    check("old.absent", oslab_space_lookup(a, PAGE, &qa));
    probe(a, oslab_mem_read_page, "revoked");
    check("old.free", old ? oslab_page_free(old) : -5);
    check("new.seed", seed(a, PAGE, 0x42, RW));
    probe(a, oslab_mem_read_page, "remapped");
  } else if (index == 3) {
    step("先从 A 读一个字节。销毁 A 后清点空闲页，再到新建的 B 里读同一地址。");
    check("old.seed", seed(a, PAGE, 0x41, RW));
    probe(a, oslab_mem_read_page, "old.read");
    check("old.deactivate", oslab_space_activate(NULL));
    if (!check("old.destroy", oslab_space_destroy(a)))
      goto finish;
    a = NULL;
    compare("destroy.capacity", baseline, capacity());
    if (!check("b.prepare", prepare(&b)))
      goto finish;
    check("b.absent", oslab_space_lookup(b, PAGE, &qb));
    probe(b, oslab_mem_read_page, "new.read");
  } else if (index == 4) {
    step("给地址空间留一张空闲页，试着连映两页。");
    if (!check("old.seed", seed(a, PAGE, 0x41, RW)))
      goto finish;
    struct oslab_mapping old_before = {0}, old_after = {0};
    check("new.old.lookup", oslab_space_lookup(a, PAGE, &old_before));
    unsigned n = 0;
    int32_t terminal = take_remaining(0, &n);
    check("pressure.errno", terminal);
    check("pressure.count", n > 0);
    if (terminal == -12 && n) {
      unsigned middle = n / 2;
      int32_t freed = oslab_page_free(held[middle]);
      check("pressure.free", freed);
      if (!freed)
        held[middle] = held[--n];
      uint64_t one = 0, extra = 0;
      int32_t got = oslab_page_alloc(&one);
      check("before.one", got);
      int32_t more = oslab_page_alloc(&extra);
      check("before.terminal", more);
      check("before.restore", !got ? oslab_page_free(one) : -5);
      if (!more)
        oslab_page_free(extra);
      check("transaction.errno", oslab_space_map_zeroed_range(a, OTHER, 2, RW));
      check("first.absent", oslab_space_lookup(a, OTHER, &qa));
      check("second.absent", oslab_space_lookup(a, OTHER + 4096, &qb));
      got = oslab_page_alloc(&one);
      check("after.one", got);
      more = oslab_page_alloc(&extra);
      check("after.terminal", more);
      check("after.restore", !got ? oslab_page_free(one) : -5);
      if (!more)
        oslab_page_free(extra);
    }
    compare("pressure.cleanup", n, release_pages(held, n));

    step("换到 0x40000000，只留三张空闲页。这次试着连映四页。");
    const uint64_t fresh = UINT64_C(0x40000000);
    static const char *before_absent[] = {
        "new.before.absent.1", "new.before.absent.2", "new.before.absent.3",
        "new.before.absent.4"};
    static const char *after_absent[] = {
        "new.after.absent.1", "new.after.absent.2", "new.after.absent.3",
        "new.after.absent.4"};
    for (unsigned i = 0; i < 4; ++i)
      check(before_absent[i],
            oslab_space_lookup(a, fresh + (uint64_t)i * 4096, &qa));
    terminal = take_remaining(0, &n);
    check("new.pressure.errno", terminal);
    check("new.pressure.count", n >= 3);
    if (terminal == -12 && n >= 3) {
      /* 归还最后三页。若有失败，把仍持有的页号挪到前面，稍后一起清理。 */
      unsigned released = 0;
      for (unsigned i = n - 3; i < n; ++i) {
        if (oslab_page_free(held[i]) == 0)
          ++released;
        else
          held[i - released] = held[i];
      }
      n -= released;
      check("new.pressure.free", released);
      int64_t before = capacity_with_held(n);
      check("new.before.capacity", before);
      /* 单是四张数据页就放不下，与内核是否提前分配页表无关。 */
      int32_t status = oslab_space_map_zeroed_range(a, fresh, 4, RW);
      check("new.transaction.errno", status);
      int64_t after = capacity_with_held(n);
      /* 实现也可以趁回滚把原有的空表归还，所以空闲页数可能增加。 */
      check("new.after.capacity", before >= 0 && after >= before);
      for (unsigned i = 0; i < 4; ++i)
        check(after_absent[i],
              oslab_space_lookup(a, fresh + (uint64_t)i * 4096, &qa));
      check("new.old.after.lookup", oslab_space_lookup(a, PAGE, &old_after));
      compare("new.old.physical", (int64_t)old_before.physical,
              (int64_t)old_after.physical);
      compare("new.old.permissions", (int64_t)old_before.permissions,
              (int64_t)old_after.permissions);
      compare("new.old.page-bytes", (int64_t)old_before.page_bytes,
              (int64_t)old_after.page_bytes);
    }
    compare("new.pressure.cleanup", n, release_pages(held, n));
    step("回到原地址读 65，再试读第一次映射失败的两张页。");
    probe(a, oslab_mem_read_page, "old.read");
    probe(a, oslab_mem_read_other, "first.read");
    probe(a, oslab_mem_read_next, "second.read");
  } else {
    step("把不相邻的两张物理页映到相邻地址，跨页复制 ABCD。");
    uint64_t pages[3] = {0};
    unsigned count = 0;
    while (count < 3 && oslab_page_alloc(&pages[count]) == 0)
      ++count;
    check("copy.allocated", count);
    if (count != 3) {
      for (unsigned i = 0; i < count; ++i)
        oslab_page_free(pages[i]);
      goto finish;
    }
    for (unsigned i = 0; i < 3; ++i)
      for (unsigned j = i + 1; j < 3; ++j)
        if (pages[i] > pages[j]) {
          uint64_t tmp = pages[i];
          pages[i] = pages[j];
          pages[j] = tmp;
        }
    check("copy.nonadjacent", pages[2] - pages[0] > 4096);
    int32_t first = oslab_space_map(a, PAGE, pages[0], RW);
    int32_t second = oslab_space_map(a, PAGE + 4096, pages[2], RW);
    check("copy.first", first);
    check("copy.second", second);
    if (first)
      oslab_page_free(pages[0]);
    if (second)
      oslab_page_free(pages[2]);
    check("copy.spare", oslab_page_free(pages[1]));
    const unsigned char bytes[4] = {0x41, 0x42, 0x43, 0x44};
    unsigned char dst[4] = {0xcc, 0xcc, 0xcc, 0xcc};
    check("copy.out", oslab_space_copy_out(a, PAGE + 4094, bytes, 4));
    check("copy.in", oslab_space_copy_in(a, dst, PAGE + 4094, 4));
    check("copy.bytes", word(dst));
    check("missing.seed", seed(a, OTHER, 0x77, RW));
    for (unsigned i = 0; i < 4; ++i)
      dst[i] = 0xcc;
    check("missing.errno", oslab_space_copy_in(a, dst, OTHER + 4094, 4));
    check("missing.unchanged", word(dst));

    /* 读失败要保留内核缓冲区，写失败也不能只写前半段。 */
    unsigned char tail[2] = {0, 0};
    check("missing.tail", oslab_space_copy_out(a, OTHER + 4094, "XY", 2));
    check("missing.write", oslab_space_copy_out(a, OTHER + 4094, bytes, 4));
    check("missing.readback", oslab_space_copy_in(a, tail, OTHER + 4094, 2));
    check("missing.write.unchanged", tail[0] | ((uint16_t)tail[1] << 8));

    check("readonly.seed", oslab_space_copy_out(a, PAGE, bytes, 4));
    check("readonly.remap", remap(a, PAGE, RO));
    check("readonly.errno", oslab_space_copy_out(a, PAGE, "xxxx", 4));
    check("readonly.copy", oslab_space_copy_in(a, dst, PAGE, 4));
    check("readonly.unchanged", word(dst));
    for (unsigned i = 0; i < 4; ++i)
      dst[i] = 0xcc;
    check("overflow.errno", oslab_space_copy_in(a, dst, UINT64_MAX - 1, 4));
    check("overflow.unchanged", word(dst));
    check("peer.create", oslab_space_create(&b));
    check("peer.errno", oslab_space_copy_in(b, dst, PAGE, 4));
    check("peer.unchanged", word(dst));
  }
finish:
  step("切回启动页表，销毁临时空间，再数一次空闲页。");
  check("cleanup.deactivate", oslab_space_activate(NULL));
  check("cleanup.a", a ? oslab_space_destroy(a) : 0);
  check("cleanup.b", b ? oslab_space_destroy(b) : 0);
  compare("cleanup.capacity", baseline, capacity());
  if (unimplemented)
    oslab_judge_case_incomplete("UNIMPLEMENTED",
                                "内存接口返回了 -38，先检查尚未实现的函数");
  else
    oslab_judge_case_end();
}

void oslab_judge_lab_4_group_sv39_testcase(void) {
  for (unsigned i = 0; i < 6; ++i)
    run_case(i);
}
void oslab_sv39_course_run(void) { oslab_judge_lab_4_group_sv39_testcase(); }
#define MEMORY_CASE(slug, index)                                               \
  void oslab_judge_lab_4_case_##slug##_testcase(void) { run_case(index); }
MEMORY_CASE(vm_permissions, 0)
MEMORY_CASE(vm_isolation, 1)
MEMORY_CASE(vm_revoke, 2)
MEMORY_CASE(vm_destroy, 3)
MEMORY_CASE(vm_rollback, 4)
MEMORY_CASE(vm_bad_pointer, 5)

/* 实验七后补做。以下调用借用任务地址空间，join 后就不能再访问它。 */
extern const unsigned char oslab_sv39_sv39_abi_c_start[],
    oslab_sv39_sv39_abi_c_end[], oslab_sv39_sv39_abi_rust_start[],
    oslab_sv39_sv39_abi_rust_end[];
static unsigned char abi_page[4096];
static void run_abi(unsigned rust) {
  unimplemented = 0;
  oslab_judge_case_begin(4, "sv39", "vm.bad-pointer", 0, rust ? "Rust" : "C",
                         "abi");
  if (ownership_failure) {
    oslab_judge_case_incomplete("PREREQUISITE", ownership_failure);
    return;
  }
  step("装入用户程序，为跨页读写准备两张物理地址不相邻的页。");
  void *warm = NULL, *space = NULL, *peer = NULL;
  uint64_t task = 0;
  int64_t baseline = -1;
  if (!check("abi.warm.create", oslab_space_create(&warm)))
    goto cleanup;
  if (!check("abi.warm.destroy", oslab_space_destroy(warm)))
    goto cleanup;
  warm = NULL;
  baseline = capacity();
  check("abi.baseline", baseline > 0);
  const unsigned char *elf =
      rust ? oslab_sv39_sv39_abi_rust_start : oslab_sv39_sv39_abi_c_start;
  const unsigned char *end =
      rust ? oslab_sv39_sv39_abi_rust_end : oslab_sv39_sv39_abi_c_end;
  if (!check("abi.create", oslab_task_create(elf, end - elf, &task)))
    goto cleanup;
  if (!check("abi.borrow", oslab_task_address_space(task, &space)))
    goto execute;
  struct oslab_mapping first = {0};
  check("abi.lookup", oslab_space_lookup(space, PAGE, &first));
  check("abi.backup", oslab_space_copy_in(space, abi_page, PAGE + 4096, 4096));
  /* 任意三张不同的页中，至少有一张不与第一页相邻。 */
  uint64_t candidates[3] = {0}, replacement = 0;
  unsigned n = 0;
  while (n < 3 && oslab_page_alloc(&candidates[n]) == 0)
    ++n;
  check("abi.candidates", n);
  for (unsigned i = 0; i < n; ++i) {
    uint64_t delta = candidates[i] > first.physical
                         ? candidates[i] - first.physical
                         : first.physical - candidates[i];
    if (!replacement && delta > 4096) {
      replacement = candidates[i];
      candidates[i] = 0;
    }
  }
  unsigned released = 0, owned = 0;
  for (unsigned i = 0; i < n; ++i)
    if (candidates[i]) {
      ++owned;
      if (!oslab_page_free(candidates[i]))
        ++released;
    }
  compare("abi.spare.free", owned, released);
  check("abi.nonadjacent", replacement != 0);
  if (replacement) {
    uint64_t old = 0;
    int32_t removed = oslab_space_unmap(space, PAGE + 4096, &old);
    check("abi.unmap", removed);
    int32_t mapped =
        removed ? -5 : oslab_space_map(space, PAGE + 4096, replacement, RW);
    check("abi.map", mapped);
    if (mapped)
      oslab_page_free(replacement);
    check("abi.old.free", !removed ? oslab_page_free(old) : -5);
    check("abi.restore",
          oslab_space_copy_out(space, PAGE + 4096, abi_page, 4096));
  }
  check("abi.peer.create", oslab_space_create(&peer));
  check("abi.peer.map", seed(peer, OTHER, 0x77, RW));
  check("abi.missing.map", map(space, UINT64_C(0x40000), RW));
  check("abi.missing.seed",
        oslab_space_copy_out(space, UINT64_C(0x40ffe), "XY", 2));
  check("abi.readonly", remap(space, PAGE, RO));
execute:
  check("abi.stdin", oslab_task_set_stdin_owner(task));
  const unsigned char input[] = {'P', 'Q'};
  oslab_judge_text("[Sv39] 送入 PQ。用户程序应读到这两个字符，只输出 ABCD。\n");
  oslab_judge_input_uart(input, sizeof(input));
  oslab_judge_output_begin();
  int32_t ran = oslab_task_run();
  oslab_judge_output_end();
  check("abi.run", ran);
  int64_t result[12] = {0};
  check("abi.result.copy",
        space ? oslab_space_copy_in(space, result, UINT64_C(0x21020),
                                    sizeof(result))
              : -5);
  const char *checks[] = {
      "abi.entered",        "abi.handshake.read", "abi.handshake.byte",
      "abi.cross.write",    "abi.missing.write",  "abi.readonly.read",
      "abi.overflow.write", "abi.peer.write",     "abi.canary",
      "abi.final.read",     "abi.final.byte",     "abi.completed"};
  for (unsigned i = 0; i < sizeof(checks) / sizeof(checks[0]); ++i)
    check(checks[i], result[i]);
cleanup:
  if (task) {
    int32_t status = -99;
    uint32_t reason = 99;
    step("回收任务，核对退出状态和空闲页数。");
    check("abi.join", oslab_task_join(task, &status, &reason));
    check("abi.exit.status", status);
    check("abi.exit.reason", reason);
  }
  check("abi.stdin.release", oslab_task_set_stdin_owner(0));
  if (warm)
    check("abi.warm.cleanup", oslab_space_destroy(warm));
  check("abi.peer.destroy", peer ? oslab_space_destroy(peer) : 0);
  compare("abi.capacity", baseline, capacity());
  if (unimplemented)
    oslab_judge_case_incomplete("UNIMPLEMENTED", "任务或内存接口返回了 -38");
  else
    oslab_judge_case_end();
}

void oslab_judge_lab_4_case_vm_bad_pointer_abi_testcase(void) {
  run_abi(0);
  run_abi(1);
}

void oslab_judge_lab_4_group_sv39_abi_testcase(void) {
  oslab_judge_lab_4_case_vm_bad_pointer_abi_testcase();
}
