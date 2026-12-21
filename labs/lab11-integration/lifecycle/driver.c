/* 生命周期公开S入口：仅普通任务、空间、MiniFS、MQ与容量API。
 * 完成事件来自U程序真正mq_recv；回收由正常地址空间借用失效和真实容量证明。
 * 所有fixture均按测试用例创建，既不读取私有账本，也不依赖前一个测试用例遗留状态。 */
#include "../../support/course-resources/course-resources.h"
#include "../../support/judge/protocol.h"
#include "../common/capacity.h"
#include "result.h"
#include "scenario.h"
#include <stddef.h>
static unsigned unavailable, check_used;
static const char *capacity_invalid;
static const char *check_names[80];
static unsigned check_counts[80];
static const char *check_labels[80];
static int64_t check_want[80], check_got[80];
static const char *const ids[] = {"lifecycle.repeated-spawn", "lifecycle.early-exit",
                                  "lifecycle.delete-cancel", "lifecycle.owner-exit",
                                  "lifecycle.resource-baseline"};
static const char *const early_variants[2][3] = {
    {"lifecycle-c-normal-then-fault", "lifecycle-c-fault-then-normal", "lifecycle-c-late-read"},
    {"lifecycle-r-normal-then-fault", "lifecycle-r-fault-then-normal", "lifecycle-r-late-read"}};
static const char *const variants[2][3] = {
    {"lifecycle-c-delete", "lifecycle-c-owner-exit", "lifecycle-c-repeat"},
    {"lifecycle-r-delete", "lifecycle-r-owner-exit", "lifecycle-r-repeat"}};
struct process {
  uint64_t id, va;
  void *space;
  struct lifecycle_result result;
};
static int different_text(const char *a, const char *b) {
  while (*a && *a == *b) {
    a++;
    b++;
  }
  return *a != *b;
}
static int check(const char *id, const char *label, int64_t want, int64_t got) {
  if (got == -38)
    unavailable = 1;
  unsigned slot = 0;
  while (slot < check_used && different_text(check_names[slot], id))
    slot++;
  if (slot == check_used) {
    check_names[check_used] = id;
    check_counts[check_used++] = 0;
  }
  /* 同一语义在各真实循环中都执行；聚合保留第一次失败，绝不以最后一次成功覆盖。
   */
  if (check_counts[slot]++ == 0 || (check_want[slot] == check_got[slot] && want != got)) {
    check_labels[slot] = label;
    check_want[slot] = want;
    check_got[slot] = got;
  }
  if (want != got)
    oslab_judge_signed_fact(label, got);
  return want == got;
}
static unsigned length(const char *s) {
  unsigned n = 0;
  while (s[n])
    n++;
  return n;
}
static int read_result(struct process *p) {
  return oslab_space_copy_in(p->space, &p->result, p->va, sizeof p->result) == sizeof p->result;
}
static int command(struct process *p, uint64_t value) {
  return check("command.copy", oslab_judge_label("command.copy"),
               oslab_judge_expected("command.copy"),
               oslab_space_copy_out(p->space, p->va + 8, &value, 8));
}
static int wait_phase(struct process *p, uint64_t phase) {
  int32_t ran = 0;
  unsigned n = 0;
  int copied = 0;
  do {
    ran = oslab_task_run_once();
    if (ran)
      break;
    copied = read_result(p);
    if (!copied)
      break;
    if (p->result.phase == phase)
      break;
  } while (++n < 2000);
  if (ran || !copied || p->result.phase != phase) {
    oslab_judge_fact("任务号", p->id);
    oslab_judge_fact("等到的位置", phase);
    oslab_judge_fact("最后读到的位置", p->result.phase);
    oslab_judge_signed_fact("run_once", ran);
  }
  return check("phase.reached", oslab_judge_label("phase.reached"),
               oslab_judge_expected("phase.reached"),
               ran == 0 && copied && p->result.phase == phase);
}
static int join_process(struct process *p) {
  int32_t status = -99;
  uint32_t reason = 99;
  int rc = oslab_task_join(p->id, &status, &reason);
  if (!check("task.join", oslab_judge_label("task.join"), oslab_judge_expected("task.join"), rc))
    return 0;
  p->id = 0;
  p->space = NULL;
  int ok = check("task.status", oslab_judge_label("task.status"),
                 oslab_judge_expected("task.status"), status);
  ok &= check("task.reason", oslab_judge_label("task.reason"), oslab_judge_expected("task.reason"),
              reason);
  return ok;
}
static int create_owner(struct process *p, unsigned rust, unsigned mode, uint64_t stale) {
  const char *name = rust ? "lifecycle-rust-owner" : "lifecycle-c-owner";
  const uint8_t *elf = 0;
  uint64_t bytes = 0;
  if (!check("owner.lookup", oslab_judge_label("owner.lookup"),
             oslab_judge_expected("owner.lookup"),
             oslab_minifs_lookup((const uint8_t *)name, length(name), &elf, &bytes)))
    return 0;
  uint8_t choice = '0' + mode, decimal[20];
  unsigned n = 0;
  uint64_t value = stale;
  do {
    decimal[n++] = (uint8_t)('0' + value % 10);
    value /= 10;
  } while (value);
  for (unsigned i = 0; i < n / 2; i++) {
    uint8_t b = decimal[i];
    decimal[i] = decimal[n - 1 - i];
    decimal[n - 1 - i] = b;
  }
  struct oslab_argument args[] = {
      {(const uint8_t *)name, length(name)}, {&choice, 1}, {decimal, n}};
  if (!check("owner.create", oslab_judge_label("owner.create"),
             oslab_judge_expected("owner.create"),
             oslab_task_create_args(elf, bytes, mode == CHECK_OLD_QUEUE ? 3 : 2, args, &p->id)))
    return 0;
  if (!check("stdin.owner", oslab_judge_label("stdin.owner"), oslab_judge_expected("stdin.owner"),
             oslab_task_set_stdin_owner(p->id)))
    return 0;
  p->va = owner_va[rust];
  if (!check("owner.space", oslab_judge_label("owner.space"), oslab_judge_expected("owner.space"),
             oslab_task_address_space(p->id, &p->space)))
    return 0;
  return wait_phase(p, 1);
}
static int child_start(struct process *p, uint64_t id, unsigned rust) {
  p->id = id;
  p->va = child_va[rust];
  if (!check("child.space", oslab_judge_label("child.space"), oslab_judge_expected("child.space"),
             oslab_task_address_space(id, &p->space)))
    return 0;
  return wait_phase(p, 1);
}
static int child_progress(struct process *p) {
  if (!command(p, 1) || !wait_phase(p, 2))
    return 0;
  return check("child.continued", oslab_judge_label("child.continued"),
               oslab_judge_expected("child.continued"), p->result.continued);
}
static int finish_input_peer(struct process *peer) {
  if (!peer->id)
    return 1;
  if (peer->space)
    command(peer, 255);
  int32_t status = -99;
  uint32_t reason = 99;
  int32_t joined = oslab_task_join(peer->id, &status, &reason);
  if (joined == 0)
    peer->id = 0;
  return check("owner.stdin.peer", oslab_judge_label("owner.stdin.peer"),
               oslab_judge_expected("owner.stdin.peer"),
               joined == 0 && status == 120 && reason == 1);
}
static int owner_exit_stdin(struct process *child) {
  /* 唯一child等待输入时run_once可以正常idle。准备另一个真实yield任务，
   * 才能在不发送输入的情况下进行有限轮观察；不要求内核提供监控或非阻塞调度hook。 */
  const char *name = "lifecycle-c-child";
  const uint8_t *elf = 0;
  uint64_t bytes = 0;
  struct process peer = {0};
  const uint8_t status_text = '0';
  struct oslab_argument args[] = {{(const uint8_t *)name, 17}, {&status_text, 1}};
  int prepared = oslab_minifs_lookup((const uint8_t *)name, 17, &elf, &bytes) == 0 &&
                 oslab_task_create_args(elf, bytes, 2, args, &peer.id) == 0;
  if (!check("owner.stdin.peer", oslab_judge_label("owner.stdin.peer"),
             oslab_judge_expected("owner.stdin.peer"), prepared))
    return 0;
  int ok = 0;
  if (!child_start(&peer, peer.id, 0))
    goto cleanup;
  oslab_judge_text("[前台输入] 父任务已回收。让子任务读一个字节。\n");
  if (!command(child, 3))
    goto cleanup;
  int32_t ran = 0;
  int copied = 0;
  for (unsigned round = 0; round < 16; ++round) {
    ran = oslab_task_run_once();
    copied = read_result(child);
    if (ran || !copied || child->result.phase == 7 || child->result.phase == 8)
      break;
  }
  if (!check("owner.stdin.ready", oslab_judge_label("owner.stdin.ready"),
             oslab_judge_expected("owner.stdin.ready"),
             ran == 0 && copied && child->result.phase == 7 && child->result.operation == -99))
    goto cleanup;
  /* 额外真实调度仍无字节：禁止把read调用前一瞬间的phase7当成已阻塞。 */
  for (unsigned round = 0; round < 8 && ran == 0; ++round)
    ran = oslab_task_run_once();
  copied = read_result(child);
  if (!check("owner.stdin.pending", oslab_judge_label("owner.stdin.pending"),
             oslab_judge_expected("owner.stdin.pending"),
             ran == 0 && copied && child->result.phase == 7 && child->result.operation == -99 &&
                 child->result.replacement == 0xa5))
    goto cleanup;
  uint8_t byte = (uint8_t)oslab_judge_expected("owner.stdin.byte");
  oslab_judge_text("[前台输入] 子任务还在等。送入 k。\n");
  oslab_judge_input_uart(&byte, 1);
  /* 无输入观察已经完成，让同伴正常退出。随后允许调度器idle等待真实UART，
   * 不以忙跑yield的固定轮数充当宿主输入到达期限。 */
  if (!finish_input_peer(&peer))
    goto cleanup;
  if (!wait_phase(child, 8))
    goto cleanup;
  ok = check("owner.stdin.return", oslab_judge_label("owner.stdin.return"),
             oslab_judge_expected("owner.stdin.return"), child->result.operation);
  ok &= check("owner.stdin.byte", oslab_judge_label("owner.stdin.byte"),
              oslab_judge_expected("owner.stdin.byte"), child->result.replacement);
  ok = ok && command(child, 4) && wait_phase(child, 1);
cleanup:
  /* 同伴只用于让普通调度有可运行工作，完成后正常终止、join并回收全部资源。 */
  ok &= finish_input_peer(&peer);
  return ok;
}
/* 输入由共同运行层异步送达。已安排字节的read不能以固定run_once轮数
 * 作为宿主到达期限；另一任务可按命令7定时睡眠，为正常空闲轮询留出机会。
 * 无待到达字节时，非所有者必须立即EBADF，有限轮观察可识别错误阻塞。 */
static int wait_input_return(struct process *p, int input_pending) {
  unsigned rounds = 0;
  int32_t ran = 0;
  int copied = 0;
  do {
    ran = oslab_task_run_once();
    if (ran)
      break;
    copied = read_result(p);
    if (!copied || p->result.phase == 8)
      break;
  } while (input_pending || ++rounds < 2000);
  oslab_judge_fact("输入观察实际用户阶段", p->result.phase);
  return ran == 0 && copied && p->result.phase == 8;
}
static void observe_pending_cancel_read(struct process *child) {
  int32_t ran = 0;
  int copied = 0;
  for (unsigned round = 0; round < 16; ++round) {
    ran = oslab_task_run_once();
    copied = read_result(child);
    if (ran || !copied || child->result.phase == 7 || child->result.phase == 8)
      break;
  }
  /* owner仍在普通yield循环。让child有机会真正进入read，不只观察调用前的标记。 */
  if (copied && child->result.phase == 7) {
    for (unsigned round = 0; round < 8 && ran == 0; ++round)
      ran = oslab_task_run_once();
    copied = read_result(child);
  }
  check("cancel.stdin.pending", oslab_judge_label("cancel.stdin.pending"),
        oslab_judge_expected("cancel.stdin.pending"),
        ran == 0 && copied && child->result.phase == 7 && child->result.operation == -99 &&
            child->result.replacement == 0xa5);
}
static int delete_cancel_stdin(struct process *owner, struct process *child) {
  oslab_judge_text("[前台输入] 完成队列已删除。先不送字符，检查先前的读取是否返回。\n");
  if (!read_result(owner) || !read_result(child) ||
      !check("cancel.stdin.boundary", oslab_judge_label("cancel.stdin.boundary"),
             oslab_judge_expected("cancel.stdin.boundary"),
             owner->result.phase == 3 && (child->result.phase == 7 || child->result.phase == 8) &&
                 child->result.continued == 0))
    return 0;
  uint8_t byte = (uint8_t)oslab_judge_expected("cancel.stdin.owner.byte");
  int child_done = wait_input_return(child, 0);
  int ok = check("cancel.stdin.revoked.done", oslab_judge_label("cancel.stdin.revoked.done"),
                 oslab_judge_expected("cancel.stdin.revoked.done"), child_done);
  int byte_pending = 0;
  if (!child_done) {
    /* 失败已记录。暂时重新授予输入，用正常read唤醒路径收尾。
     * 若此次read未消费x，则该字节继续留给owner。 */
    oslab_judge_text("[前台输入] 原来的读取没有返回。清理时暂时把输入交回子任务。\n");
    if (oslab_task_set_stdin_owner(child->id) != 0 || !command(owner, 7))
      return 0;
    oslab_judge_input_uart(&byte, 1);
    if (!wait_input_return(child, 1) || oslab_task_set_stdin_owner(owner->id) != 0)
      return 0;
    byte_pending = child->result.operation <= 0;
  }
  ok &= check("cancel.stdin.revoked.return", oslab_judge_label("cancel.stdin.revoked.return"),
              oslab_judge_expected("cancel.stdin.revoked.return"), child->result.operation);
  ok &= check("cancel.stdin.revoked.byte", oslab_judge_label("cancel.stdin.revoked.byte"),
              oslab_judge_expected("cancel.stdin.revoked.byte"), child->result.replacement);
  if (!command(child, 4) || !wait_phase(child, 1) || !command(child, 7))
    return 0;
  oslab_judge_text("[前台输入] 送入 x，让父任务读一个字节。\n");
  if (!byte_pending)
    oslab_judge_input_uart(&byte, 1);
  if (!command(owner, 5))
    return 0;
  if (!check("cancel.stdin.owner.done", oslab_judge_label("cancel.stdin.owner.done"),
             oslab_judge_expected("cancel.stdin.owner.done"), wait_input_return(owner, 1)))
    return 0;
  ok &= check("cancel.stdin.owner.return", oslab_judge_label("cancel.stdin.owner.return"),
              oslab_judge_expected("cancel.stdin.owner.return"), owner->result.input_return);
  ok &= check("cancel.stdin.owner.byte", oslab_judge_label("cancel.stdin.owner.byte"),
              oslab_judge_expected("cancel.stdin.owner.byte"), owner->result.input_byte);
  int owner_consumed = owner->result.input_return > 0;
  oslab_judge_text("[前台输入] 子任务现在再读一次，应返回 -9。\n");
  if (!command(owner, 7) || !command(child, 3))
    return 0;
  /* 若漏掉取消时的输入归还，owner先返回EBADF，x仍待到达/领取；
   * 此时让仍错误持有fd0的child读走x，才能报告有效FAIL并正常清理，
   * 不能在owner失败后再等一个永远不会属于它的字节。 */
  child_done = wait_input_return(child, !owner_consumed);
  ok &= check("cancel.stdin.child.done", oslab_judge_label("cancel.stdin.child.done"),
              oslab_judge_expected("cancel.stdin.child.done"), child_done);
  if (!child_done) {
    /* owner已取得x后，child的非所有者read仍不返回，是已经观察到的失败。
     * 仅为结束错误阻塞，再授予child输入并发送恢复字节；原失败会保留。 */
    oslab_judge_text("[前台输入] 子任务仍在等待。记录错误后再送一个字符，让它退出。\n");
    int32_t rc = oslab_task_set_stdin_owner(child->id);
    oslab_judge_signed_fact("失败清理设置child输入实际返回", rc);
    uint8_t recovery = 'r';
    oslab_judge_input_uart(&recovery, 1);
    if (!wait_input_return(child, 1))
      return 0;
  }
  ok &= check("cancel.stdin.child.return", oslab_judge_label("cancel.stdin.child.return"),
              oslab_judge_expected("cancel.stdin.child.return"), child->result.operation);
  ok &= check("cancel.stdin.child.byte", oslab_judge_label("cancel.stdin.child.byte"),
              oslab_judge_expected("cancel.stdin.child.byte"), child->result.replacement);
  if (!owner_consumed && child->result.operation <= 0) {
    /* 两个read都失败时，已安排的x尚未被领取。先保留前面的失败事实，
     * 只在清理阶段显式授予owner，再由其普通read领走x，避免流入后续测试。 */
    oslab_judge_text("[前台输入] 两个任务都没有取走 x。清理时交给父任务读取。\n");
    int32_t rc = oslab_task_set_stdin_owner(owner->id);
    oslab_judge_signed_fact("失败清理设置owner输入实际返回", rc);
    if (rc || !command(owner, 6) || !wait_phase(owner, 3) || !command(owner, 5) ||
        !wait_input_return(owner, 1))
      return 0;
  }
  /* 两个真实read已经结束，先恢复各自原来的命令等待，再继续原生命周期场景。
   * 返回失败时外层仍会发255、run/join，不遗留一个忽略退出命令的阻塞read。 */
  if (!command(child, 4) || !wait_phase(child, 1) || !command(owner, 6) || !wait_phase(owner, 3))
    return 0;
  return ok;
}
/* 发出退出命令后还未调度，子任务仍活着。现在就开始等它，把 join
 * 交回的退出值与稍后从完成队列取出的记录分别核对。 */
static int finish_child(struct process *p) {
  if (!command(p, 2))
    return 0;
  int32_t status = -1;
  uint32_t reason = 0;
  int rc = oslab_task_join(p->id, &status, &reason);
  if (!check("child.join", oslab_judge_label("child.join"), oslab_judge_expected("child.join"), rc))
    return 0;
  /* 从这里开始，哪怕状态值不符合预期，清理代码也不能再写旧空间。 */
  p->space = NULL;
  int ok =
      check("child.status", oslab_judge_label("child.status"), oslab_judge_expected("child.status"),
            oslab_judge_sample_i64("child.status", status));
  ok &= check("child.reason", oslab_judge_label("child.reason"),
              oslab_judge_expected("child.reason"), reason);
  return ok;
}
static int child_gone(struct process *p) {
  void *out = (void *)(uintptr_t)0x1234;
  int32_t rc = 0;
  unsigned n = 0;
  do {
    if (oslab_task_run_once())
      break;
    rc = oslab_task_address_space(p->id, &out);
    if (rc == -2)
      break;
  } while (++n < 2000);
  int ok = check("child.reaped", oslab_judge_label("child.reaped"),
                 oslab_judge_expected("child.reaped"), rc);
  /* 失败输出不改：每次成功借用后重设sentinel另做一次失败请求。 */
  out = (void *)(uintptr_t)0x1234;
  ok &= check("child.gone.again", oslab_judge_label("child.gone.again"),
              oslab_judge_expected("child.gone.again"), oslab_task_address_space(p->id, &out));
  ok &= check("child.gone.output", oslab_judge_label("child.gone.output"),
              oslab_judge_expected("child.gone.output"), (uintptr_t)out);
  if (ok)
    p->space = 0;

  return ok;
}
static int completion(const struct lifecycle_record *r, uint64_t child, int32_t status,
                      uint32_t reason) {
  if (r->kind != 2 || r->length || r->source != child || r->status != status ||
      r->reason != reason || r->reserved)
    return 0;
  for (unsigned i = 0; i < 64; i++)
    if (r->payload[i])
      return 0;
  return 1;
}
static int canary(const struct lifecycle_record *r) {
  for (unsigned i = 0; i < sizeof(*r); i++)
    if (((const uint8_t *)r)[i] != 0xa5)
      return 0;
  return 1;
}
static int sentinel(struct process *owner, uint64_t queue, uint64_t command_value, unsigned cycle) {
  struct oslab_mq_message message = {.requested_kind = 0, .payload_length = 8};
  for (unsigned i = 0; i < 8; i++)
    message.payload[i] = (uint8_t)(0x60 + cycle + i);
  if (!check("sentinel.send", oslab_judge_label("sentinel.send"),
             oslab_judge_expected("sentinel.send"), oslab_mq_send(0, queue, &message)))
    return 0;
  if (!command(owner, command_value) || !wait_phase(owner, 4))
    return 0;
  const struct lifecycle_record *r = &owner->result.records[1];
  int ok = r->kind == 1 && r->length == 8 && r->source == 0 && r->status == 0 && r->reason == 0 &&
           r->reserved == 0;
  for (unsigned i = 0; i < 64; i++)
    if (r->payload[i] != (i < 8 ? message.payload[i] : 0))
      ok = 0;
  return check("sentinel.unique", oslab_judge_label("sentinel.unique"),
               oslab_judge_expected("sentinel.unique"), ok);
}
/* 不把参考实现的槽数写成课程ABI。先在课程堆中准备ID存储，再创建，
 * 因而每个成功发布的任务始终有可清理的记录；课程存储耗尽也不会丢最后一个ID。 */
static int64_t task_capacity(void) {
  const uint8_t *elf = 0;
  uint64_t bytes = 0;
  uint64_t *created = 0;
  size_t count = 0, slots = 0;
  int32_t rc = oslab_minifs_lookup((const uint8_t *)"lifecycle-capacity", 18, &elf, &bytes);
  int bad = 0;
  if (rc) {
    if (rc == -38)
      unavailable = 1;
    oslab_judge_signed_fact("容量程序查找实际返回", rc);
    return rc;
  }
  while (1) {
    if (count == slots) {
      if (slots > SIZE_MAX / 2 / sizeof *created) {
        capacity_invalid = "课程保存任务号的数组太大";
        break;
      }
      size_t next_slots = slots ? slots * 2 : 8;
      uint64_t *next = oslab_heap_alloc(next_slots * sizeof *next, 16);
      if (!next) {
        capacity_invalid = "测试未能为任务号分配足够的内存";
        break;
      }
      for (size_t i = 0; i < count; i++)
        next[i] = created[i];
      oslab_heap_free(created);
      created = next;
      slots = next_slots;
    }
    uint64_t id = 0;
    rc = oslab_task_create(elf, bytes, &id);
    if (rc) {
      if (rc == -38)
        unavailable = 1;
      /* 正常失败必须输出0。若错误实现仍留下非零ID，也先记录并尝试清理。 */
      if (id) {
        created[count++] = id;
        bad = 1;
      }
      break;
    }
    created[count++] = id;
    if (!id) {
      bad = 1;
      break;
    }
  }
  oslab_judge_signed_fact("最后一次容量create实际返回", rc);
  oslab_judge_fact("本轮记录的任务ID数", count);
  if (count) {
    int32_t ran = oslab_task_run();
    if (ran) {
      bad = 1;
      oslab_judge_signed_fact("容量任务运行实际返回", ran);
    }
  }
  for (size_t i = 0; i < count; i++) {
    int32_t status = -99;
    uint32_t reason = 99;
    int32_t joined = oslab_task_join(created[i], &status, &reason);
    if (joined || status || reason != 1) {
      bad = 1;
      oslab_judge_fact("容量清理任务ID", created[i]);
      oslab_judge_signed_fact("容量join实际返回", joined);
      if (!joined) {
        oslab_judge_signed_fact("退出状态", status);
        oslab_judge_fact("退出原因", reason);
      }
      if (capacity_invalid)
        capacity_invalid = "保存任务号的空间不足，且已创建的任务未能全部回收";
    }
  }
  oslab_heap_free(created);
  if (capacity_invalid)
    return -5;
  return !bad && (rc == -11 || rc == -12) ? (int64_t)count : -5;
}
static void run_case(unsigned index, unsigned rust, unsigned variant) {
  unavailable = 0;
  capacity_invalid = 0;
  check_used = 0;
  const char *scenario = index == 1 ? early_variants[rust][variant] : variants[rust][variant];
  oslab_judge_case_begin(11, "lifecycle", ids[index], NULL, scenario, "main");
  oslab_judge_text("[任务回收] 挂载镜像，启动父任务。\n");
  struct process owner = {0}, child = {0};
  void *warm = 0;
  uint8_t *image = 0;
  int mounted = 0, flow = 0;
  unsigned completed_cycles = 0;
  int64_t pages = -1, queues = -1, tasks = -1;
  if (!check("warm.create", oslab_judge_label("warm.create"), oslab_judge_expected("warm.create"),
             oslab_space_create(&warm)))
    goto cleanup;
  if (!check("warm.destroy", oslab_judge_label("warm.destroy"),
             oslab_judge_expected("warm.destroy"), oslab_space_destroy(warm)))
    goto cleanup;
  warm = 0;
  image = oslab_heap_alloc(IMAGE_BYTES, 16);
  if (!check("fixture.buffer", oslab_judge_label("fixture.buffer"),
             oslab_judge_expected("fixture.buffer"), image != 0))
    goto cleanup;
  if (!check("fixture.input", oslab_judge_label("fixture.input"), IMAGE_BYTES,
             oslab_course_input_copy("lab11-integration/lifecycle/inputs/ramdisk.img", image,
                                     IMAGE_BYTES)))
    goto cleanup;
  if (!check("fs.mount", oslab_judge_label("fs.mount"), oslab_judge_expected("fs.mount"),
             oslab_minifs_mount(image, IMAGE_BYTES)))
    goto cleanup;
  mounted = 1;
  pages = page_capacity();
  queues = queue_capacity();
  tasks = task_capacity();
  oslab_judge_signed_fact("开始前可建任务数", tasks);
  /* 课程记录不足时没有完成容量测量，不伪造学生容量为0或流程失败。 */
  if (capacity_invalid)
    goto cleanup;
  if (!check("pages.positive", oslab_judge_label("pages.positive"),
             oslab_judge_expected("pages.positive"), pages > 0) ||
      !check("queues.available", oslab_judge_label("queues.available"),
             oslab_judge_expected("queues.available"), queues) ||
      !check("tasks.available", oslab_judge_label("tasks.available"),
             oslab_judge_expected("tasks.available"), tasks > 0))
    goto cleanup;
  /* 父任务先接收和子任务先退出走同一条通知队列。异常之后还应能再次启动。 */
  static const unsigned early[] = {NORMAL_THEN_FAULT, FAULT_THEN_NORMAL, LATE_READ};
  static const unsigned ordinary[] = {DELETE_QUEUE, EXIT_OWNER, REPEAT_CHILDREN};
  unsigned mode = index == 1 ? early[variant] : ordinary[variant];
  unsigned cycles = mode == REPEAT_CHILDREN                                    ? 9
                    : (mode == NORMAL_THEN_FAULT || mode == FAULT_THEN_NORMAL) ? 2
                                                                               : 1;
  uint64_t prior[9] = {0};
  if (!create_owner(&owner, rust, mode, 0))
    goto cleanup;
  for (unsigned i = 0; i < cycles; i++) {
    if (i && !wait_phase(&owner, 1))
      goto cleanup;
    if (!check("queue.created", oslab_judge_label("queue.created"),
               oslab_judge_expected("queue.created"), owner.result.queue > 0) ||
        !command(&owner, 1) || !wait_phase(&owner, 2))
      goto cleanup;
    child.id = (uint64_t)owner.result.child;
    oslab_judge_signed_fact("子任务号", owner.result.child);
    if (!check("child.spawn", oslab_judge_label("child.spawn"), oslab_judge_expected("child.spawn"),
               owner.result.child > 0))
      goto cleanup;
    int distinct = 1;
    for (unsigned j = 0; j < i; j++)
      if (prior[j] == child.id)
        distinct = 0;
    prior[i] = child.id;
    if (!check("child.unique", oslab_judge_label("child.unique"),
               oslab_judge_expected("child.unique"), distinct))
      goto cleanup;
    int trap = (mode == NORMAL_THEN_FAULT && i == 1) || (mode == FAULT_THEN_NORMAL && i == 0);
    if (!trap && !child_start(&child, child.id, rust))
      goto cleanup;
    uint64_t queue = owner.result.queue;
    if (mode == DELETE_QUEUE || mode == EXIT_OWNER) {
      oslab_judge_text("[任务回收] 暂停子任务，先让父任务删除队列或退出。\n");
      if (index == 2) {
        oslab_judge_text("[前台输入] 子任务正在等输入，此时删除完成队列。\n");
        if (!command(&child, 3))
          goto cleanup;
        observe_pending_cancel_read(&child);
      }
      if (!command(&owner, 2))
        goto cleanup;
      if (mode == DELETE_QUEUE) {
        if (!wait_phase(&owner, 3))
          goto cleanup;
        queue = owner.result.replacement;
        if (index == 2 && !delete_cancel_stdin(&owner, &child))
          goto cleanup;
      } else {
        /* phase3仍不是退出证据：让正常调度继续，再由普通join取得真实终态。 */
        if (!wait_phase(&owner, 3))
          goto cleanup;
        for (unsigned round = 0; round < 8; round++)
          if (oslab_task_run_once())
            goto cleanup;
        if (!join_process(&owner))
          goto cleanup;
        if (index == 3 && !owner_exit_stdin(&child))
          goto cleanup;
        if (!create_owner(&owner, rust, CHECK_OLD_QUEUE, queue))
          goto cleanup;
        queue = owner.result.queue;
      }
      if (!check("notification.read", oslab_judge_label("notification.read"),
                 oslab_judge_expected("notification.read"), owner.result.operation) ||
          !check("notification.fields", oslab_judge_label("notification.fields"),
                 oslab_judge_expected("notification.fields"), canary(&owner.result.records[0])))
        goto cleanup;
      if (!check("queue.created", oslab_judge_label("queue.created"),
                 oslab_judge_expected("queue.created"), queue > 0) ||
          !child_progress(&child) || !finish_child(&child) || !child_gone(&child))
        goto cleanup;
      if (!sentinel(&owner, queue, mode == EXIT_OWNER ? 1 : 3, i) || !command(&owner, 4))
        goto cleanup;
    } else {
      /* repeat的八轮先实际调用recv，子仍暂停；第八轮(index7)反向安排，
       * 先真正终止再recv。既覆盖等待通知，也覆盖提前完成后的保留。 */
      int waiting_first = mode == REPEAT_CHILDREN && i != 7;
      if (waiting_first) {
        oslab_judge_text("[任务回收] 父任务开始等待消息，再让子任务退出。\n");
        if (!command(&owner, 2) || !wait_phase(&owner, 6))
          goto cleanup;
      }
      int32_t expected = mode == REPEAT_CHILDREN ? (i == 8 ? 23 : (int32_t)i)
                         : mode == LATE_READ     ? 7
                                                 : 0;
      if (!trap && (!child_progress(&child) || !finish_child(&child)))
        goto cleanup;
      if (!child_gone(&child))
        goto cleanup;
      if (!waiting_first) {
        oslab_judge_text("[任务回收] 子任务已回收，父任务现在开始接收通知。\n");
        if (!command(&owner, 2))
          goto cleanup;
      }
      if (!wait_phase(&owner, 3))
        goto cleanup;
      if (trap)
        expected = -1;
      oslab_judge_signed_fact("通知中的退出状态", owner.result.records[0].status);
      oslab_judge_signed_fact("通知中的退出原因", owner.result.records[0].reason);
      if (!check("notification.read", oslab_judge_label("notification.read"),
                 oslab_judge_expected("notification.read"), owner.result.operation) ||
          !check("notification.fields", oslab_judge_label("notification.fields"),
                 oslab_judge_expected("notification.fields"),
                 completion(&owner.result.records[0], child.id, expected, trap ? 2 : 1)))
        goto cleanup;
      if (!sentinel(&owner, queue, 3, i) || !command(&owner, 4))
        goto cleanup;
    }
    completed_cycles++;
  }
  if (!check("task.run", oslab_judge_label("task.run"), oslab_judge_expected("task.run"),
             oslab_task_run()) ||
      !join_process(&owner))
    goto cleanup;
  check("cycles.completed", oslab_judge_label("cycles.completed"), cycles, completed_cycles);
  flow = completed_cycles == cycles;
cleanup:
  if (!capacity_invalid)
    check("flow.completed", oslab_judge_label("flow.completed"),
          oslab_judge_expected("flow.completed"), flow);
  if (!flow) {
    /* 失败可能发生在任务退出之后。重新借用成功才写入退出指令。 */
    if (child.space && !oslab_task_address_space(child.id, &child.space))
      command(&child, 255);
    if (owner.space && !oslab_task_address_space(owner.id, &owner.space))
      command(&owner, 255);
    if (owner.id) {
      oslab_judge_text("[任务回收] 提前结束，通知其余任务退出。\n");
      oslab_task_run();
      join_process(&owner);
    }
  }
  if (warm)
    oslab_space_destroy(warm);
  if (mounted) {
    if (tasks >= 0) {
      int64_t restored = task_capacity();
      if (!capacity_invalid)
        check("tasks.restored", oslab_judge_label("tasks.restored"), tasks, restored);
    }
    check("fs.unmount", oslab_judge_label("fs.unmount"), oslab_judge_expected("fs.unmount"),
          oslab_minifs_unmount());
  }
  if (queues >= 0)
    check("queues.restored", oslab_judge_label("queues.restored"), queues, queue_capacity());
  if (pages >= 0)
    check("pages.restored", oslab_judge_label("pages.restored"), pages, page_capacity());
  oslab_heap_free(image);
  for (unsigned i = 0; i < check_used; i++)
    oslab_judge_check_i64(check_names[i], check_labels[i], check_want[i], check_got[i]);
  if (capacity_invalid)
    oslab_judge_case_incomplete("INVALID", capacity_invalid);
  else if (unavailable)
    oslab_judge_case_incomplete("UNIMPLEMENTED", "任务或队列接口返回了 -38");
  else
    oslab_judge_case_end();
}
void oslab_judge_lab_11_case_lifecycle_repeated_spawn_testcase(void) {
  for (unsigned r = 0; r < 2; r++)
    run_case(0, r, 2);
}
void oslab_judge_lab_11_case_lifecycle_early_exit_testcase(void) {
  for (unsigned r = 0; r < 2; r++)
    for (unsigned v = 0; v < 3; v++)
      run_case(1, r, v);
}
void oslab_judge_lab_11_case_lifecycle_delete_cancel_testcase(void) {
  for (unsigned r = 0; r < 2; r++)
    run_case(2, r, 0);
}
void oslab_judge_lab_11_case_lifecycle_owner_exit_testcase(void) {
  for (unsigned r = 0; r < 2; r++)
    run_case(3, r, 1);
}
void oslab_judge_lab_11_case_lifecycle_resource_baseline_testcase(void) {
  for (unsigned r = 0; r < 2; r++)
    for (unsigned v = 0; v < 3; v++)
      run_case(4, r, v);
}
void oslab_judge_lab_11_group_lifecycle_testcase(void) {
  oslab_judge_lab_11_case_lifecycle_repeated_spawn_testcase();
  oslab_judge_lab_11_case_lifecycle_early_exit_testcase();
  oslab_judge_lab_11_case_lifecycle_delete_cancel_testcase();
  oslab_judge_lab_11_case_lifecycle_owner_exit_testcase();
  oslab_judge_lab_11_case_lifecycle_resource_baseline_testcase();
}
