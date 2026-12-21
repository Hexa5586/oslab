/* 实验八测普通消息。实验十另测子任务的退出通知。
 * 每个任务有自己的数据页，S 态只通过实验四和实验七的公开接口读写它。 */
#include "../course-resources/course-resources.h"
#include "../judge/protocol.h"
#include "actor-layout.h"
#include <oslab/core-services.h>
#include <oslab/framework.h>
#include <oslab/memory.h>
#include "input/work.h"

extern const char *oslab_judge_core_services_block_reason(void);
extern void oslab_judge_core_services_stop(const char *reason);

struct actor {
  uint64_t id;
  void *space;
  int ended, joined, expected;
  struct mq_work data;
};

struct scenario {
  uint8_t *elf;
  uint64_t bytes, va;
  struct actor tasks[4];
  unsigned created, joined, normal, statuses;
  uint64_t held[16]; /* 由内核持有的队列，按创建的逆序清理。 */
  unsigned count;
  int error, dirty;
  const char *detail;
};

static int check(const char *key, int64_t actual) {
  return oslab_judge_check_i64(key, oslab_judge_label(key), oslab_judge_expected(key), actual);
}

static int fail(struct scenario *s, const char *step, int64_t actual) {
  oslab_judge_signed_fact(step, actual);
  s->error = actual;
  s->detail = step;
  return 0;
}

static int write_user(struct scenario *s, struct actor *a, size_t offset, const void *data,
                      size_t n) {
  int64_t rc = oslab_space_copy_out(a->space, s->va + offset, data, n);
  return rc == (int64_t)n || fail(s, "向新任务的数据区写入参数失败", rc);
}

static struct actor *start(struct scenario *s, enum role role, uint64_t q, uint64_t arg) {
  struct actor *a = &s->tasks[s->created];
  int rc = oslab_task_create(s->elf, s->bytes, &a->id);
  if (rc || !a->id) {
    fail(s, "创建用户任务失败，成功时应当返回正任务号", rc);
    return NULL;
  }
  a->expected = role == CHILD ? 23 : 0;
  ++s->created;
  rc = oslab_task_address_space(a->id, &a->space);
  if (rc || !a->space) {
    fail(s, "未能借用任务的地址空间", rc);
    return NULL;
  }
  struct mq_work *data = &a->data;
  data->role = role;
  data->queue = q;
  data->arg = arg;
  /* 未执行的调用不参与判定，提前返回的路径只报告已经发生的错误。 */
  memset(data->received, 0xa5, sizeof data->received);
  return write_user(s, a, 0, data, sizeof *data) ? a : NULL;
}

static int snapshot(struct scenario *s, struct actor *a) {
  int64_t rc = oslab_space_copy_in(a->space, &a->data, s->va, sizeof a->data);
  return rc == (int64_t)sizeof a->data || fail(s, "未能读回任务的结果", rc);
}

/* phase=1 表示已经走到接收或让出处理器的位置。抢占可能发生在下一次
 * ecall 之前。是否等到了正确的消息，还要用返回值和完整的接收记录判断。 */
static int advance(struct scenario *s, struct actor *a, uint64_t phase) {
  do {
    int rc = oslab_task_run_once();
    if (rc)
      return fail(s, "run_once 调度失败", rc);
    if (!snapshot(s, a))
      return 0;
  } while (a->data.phase < phase);
  return 1;
}

static int release(struct scenario *s, struct actor *a) {
  const uint64_t one = 1;
  return write_user(s, a, offsetof(struct mq_work, release), &one, sizeof one);
}

/* 先读出用户态结果，最后才 join。这样可检查已经退出而尚未回收的任务。 */
static int finish(struct scenario *s) {
  int rc = oslab_task_run();
  if (rc)
    return fail(s, "run 未能运行到全部任务结束", rc);
  int ok = 1;
  for (unsigned i = 0; i < s->created; ++i) {
    struct actor *a = &s->tasks[i];
    if (!a->joined && !a->ended) {
      a->ended = 1;
      if (!snapshot(s, a))
        ok = 0;
      else if (a->data.phase != 2)
        ok = fail(s, "用户程序提前结束，尚未保存全部收发结果", a->data.phase);
    }
  }
  return ok;
}

static int join(struct scenario *s, struct actor *a) {
  int32_t status = -1;
  uint32_t reason = 0;
  int rc = oslab_task_join(a->id, &status, &reason);
  if (rc)
    return fail(s, "join 回收任务失败", rc);
  int expected = a->expected;
  ++s->joined;
  s->normal += reason == 1;
  s->statuses += status == expected;
  a->joined = 1;
  if (reason != 1 || status != expected) {
    oslab_judge_fact("task", a->id);
    oslab_judge_fact("exit_reason", reason);
    oslab_judge_signed_fact("exit_status", status);
  }
  return 1;
}

static uint64_t open_queue(struct scenario *s, struct actor *owner) {
  uint64_t q = 0;
  int rc = oslab_mq_create(owner ? owner->id : 0, &q);
  if (rc || !q) {
    fail(s, "mq_create 创建队列失败或返回了 0 号句柄", rc);
    return 0;
  }
  if (!owner)
    s->held[s->count++] = q;
  else if (!write_user(s, owner, offsetof(struct mq_work, queue), &q, sizeof q))
    return 0;
  return q;
}

static int next_generation(uint64_t old, int64_t newer) {
  return old > UINT32_MAX && newer > 0 && (uint64_t)newer == old + (UINT64_C(1) << 32);
}

/* 返回第一处不同的字节偏移，-1 表示整个结构相等。 */
static int difference(const struct oslab_mq_record *actual, const struct oslab_mq_record *expected,
                      unsigned index) {
  const uint8_t *a = (const uint8_t *)actual, *e = (const uint8_t *)expected;
  for (unsigned i = 0; i < sizeof *expected; ++i)
    if (a[i] != e[i]) {
      oslab_judge_fact("record_index", index);
      oslab_judge_fact("record_offset", i);
      oslab_judge_fact("expected_byte", e[i]);
      oslab_judge_fact("actual_byte", a[i]);
      return (int)i;
    }
  return -1;
}

static int ordinary(struct actor *a, unsigned i, uint64_t source, uint8_t tag) {
  struct oslab_mq_record expected = {
      .kind = 1, .payload_length = 1, .source_task_id = source, .payload = {tag}};
  return difference(&a->data.received[i], &expected, i);
}

static int intact(struct actor *a) {
  struct oslab_mq_record before;
  memset(&before, 0xa5, sizeof before);
  return difference(&a->data.received[0], &before, 0);
}

static int64_t first_error(const int64_t *values, unsigned n) {
  for (unsigned i = 0; i < n; ++i)
    if (values[i]) {
      oslab_judge_fact("call_index", i);
      return values[i];
    }
  return 0;
}

/* WRAP 和 CANCEL 都发送从 0 起的连续编号。CANCEL 的第 0 个缓冲留给旧 ID。 */
static void sequence(struct actor *a, unsigned n, unsigned offset) {
  int bad = -1;
  for (unsigned i = 0; i < n && bad < 0; ++i)
    bad = ordinary(a, offset + i, a->id, (uint8_t)i);
  check("records", bad);
}

#if MQ_LAB == 8
static int fifo(struct scenario *s) {
  uint64_t q = open_queue(s, NULL);
  if (!q)
    return 0;
  /* 每次只让一个发送者运行，提交的顺序便与时间片长短无关。 */
  int64_t denied = 0;
  unsigned sent = 0;
  for (unsigned i = 0; i < 3; ++i) {
    struct actor *a = start(s, SEND_ONE, q, 'A' + i);
    if (!a || !finish(s))
      return 0;
    if (!i || a->data.result[0] != -OSLAB_EPERM)
      denied = a->data.result[0];
    if (a->data.result[0] == 0)
      return fail(s, "非所有者删除队列应返回 -1", a->data.result[0]);
    if (a->data.result[1])
      return fail(s, "普通发送失败，无法收齐 A、B、C", a->data.result[1]);
    ++sent;
  }
  check("nonowner", denied);
  struct oslab_mq_message m = {.payload_length = 64};
  for (unsigned i = 0; i < 64; ++i)
    m.payload[i] = (uint8_t)i;
  int rc = oslab_mq_send(0, q, &m);
  if (rc)
    return fail(s, "内核发送 64 字节消息失败", rc);
  check("send", sent);
  check("kernel.send", rc);
  struct actor *r = start(s, READ_FOUR, q, 0);
  if (!r || !finish(s))
    return 0;
  check("receive", first_error(r->data.result, 4));
  int bad = -1;
  for (unsigned i = 0; i < 3 && bad < 0; ++i)
    bad = ordinary(r, i, s->tasks[i].id, 'A' + i);
  check("abc", bad);
  struct oslab_mq_record expected = {.kind = 1, .payload_length = 64};
  for (unsigned i = 0; i < 64; ++i)
    expected.payload[i] = (uint8_t)i;
  check("kernel", difference(&r->data.received[3], &expected, 3));
  return 1;
}

static int capacity(struct scenario *s) {
  unsigned ordered = 0;
  for (unsigned i = 0; i < 15; ++i) {
    uint64_t q = open_queue(s, NULL);
    if (!q)
      return 0;
    ordered += (uint32_t)q == i && q >> 32 > 0 && q >> 63 == 0;
  }
  check("slots", ordered);
  struct actor *a = start(s, WRAP, 0, 0);
  if (!a || !finish(s))
    return 0;
  const int64_t *rc = a->data.result;
  if (rc[0] <= 0)
    return fail(s, "已有 15 条队列，第 16 次创建应当成功", rc[0]);
  check("slot", (uint32_t)rc[0]);
  check("limit", rc[1]);
  if (!check("fill", first_error(rc + 10, 16)))
    return 1;
  check("full", rc[2]);
  check("full.null", rc[3]);
  check("full.kind", rc[4]);
  check("full.length", rc[5]);
  check("full.tail", rc[6]);
  if (!check("take", first_error(rc + 32, 5)) || !check("refill", first_error(rc + 26, 5)))
    return 1;
  check("full.again", rc[7]);
  if (!check("drain", first_error(rc + 37, 16)))
    return 1;
  sequence(a, 21, 0);
  check("destroy", rc[8]);
  check("reuse", next_generation(rc[0], rc[9]));
  if (rc[9] > 0)
    check("close", rc[53]);
  return 1;
}

static struct actor *receiver(struct scenario *s, uint64_t q, int removing) {
  struct actor *a = start(s, WAIT, q, removing);
  if (!a || !advance(s, a, 1))
    return NULL;
  return a;
}

static int competing(struct scenario *s) {
  uint64_t q = open_queue(s, NULL);
  if (!q)
    return 0;
  struct actor *a = receiver(s, q, 0);
  struct actor *b = a ? receiver(s, q, 0) : NULL;
  if (!b || !snapshot(s, a))
    return 0;
  check("waiting", (a->data.phase == 1) + (b->data.phase == 1));
  struct actor *sender = start(s, SEND_TWO, q, 0);
  if (!sender || !advance(s, sender, 2))
    return 0;
  /* 如果发送本身出了错，删掉空队列让等待者能从 recv 返回。 */
  if (!check("send", first_error(sender->data.result, 2))) {
    int rc = oslab_mq_destroy(0, q);
    if (rc)
      return fail(s, "发送失败后无法唤醒等待者", rc);
    --s->count;
  }
  if (!finish(s))
    return 0;
  check("receive.1", a->data.result[0]);
  check("receive.2", b->data.result[0]);
  int a_first = a->data.received[0].payload[0] == 'A';
  check("record.1", ordinary(a, 0, sender->id, a_first ? 'A' : 'B'));
  check("record.2", ordinary(b, 0, sender->id, a_first ? 'B' : 'A'));
  return 1;
}

static int bad_pointer(struct scenario *s) {
  uint64_t q = open_queue(s, NULL);
  struct actor *a = q ? start(s, POINTERS, q, 0) : NULL;
  if (!a || !finish(s))
    return 0;
  const int64_t *rc = a->data.result;
  check("send.null", rc[0]);
  check("send.wrap", rc[1]);
  check("send.cross", rc[2]);
  if (!check("send", first_error(rc + 3, 2)) || !check("markers", first_error(rc + 10, 3)))
    return 1;
  check("recv.wrap", rc[5]);
  check("recv.null", rc[6]);
  check("recv.cross", rc[7]);
  check("prefix", rc[8]);
  check("retry", first_error(rc + 13, 2));
  check("record.1", ordinary(a, 0, a->id, 'A'));
  check("record.2", ordinary(a, 1, a->id, 'B'));
  return 1;
}

static int delete_waiters(struct scenario *s) {
  uint64_t q = open_queue(s, NULL);
  if (!q)
    return 0;
  struct actor *a = receiver(s, q, 1);
  struct actor *b = a ? receiver(s, q, 1) : NULL;
  if (!b || !snapshot(s, a))
    return 0;
  check("waiting", (a->data.phase == 1) + (b->data.phase == 1));
  int rc = oslab_mq_destroy(0, q);
  if (rc)
    return fail(s, "内核删除自己的队列失败", rc);
  --s->count;
  /* 旧任务再次运行之前就复用同一槽。把旧 ID 误当成新 ID 会读到 X 或 Y。 */
  uint64_t newer = open_queue(s, NULL);
  if (!newer)
    return 0;
  check("reuse", next_generation(q, newer));
  struct oslab_mq_message m = {.payload_length = 1, .payload = {'X'}};
  check("new.1", oslab_mq_send(0, newer, &m));
  m.payload[0] = 'Y';
  check("new.2", oslab_mq_send(0, newer, &m));
  if (!finish(s))
    return 0;
  check("receive.1", a->data.result[0]);
  check("receive.2", b->data.result[0]);
  check("intact.1", intact(a));
  check("intact.2", intact(b));
  check("stale.send.1", a->data.result[1]);
  check("stale.send.2", b->data.result[1]);
  check("stale.recv.1", a->data.result[2]);
  check("stale.recv.2", b->data.result[2]);
  check("stale.destroy", oslab_mq_destroy(0, q));
  return 1;
}

static int owner_exit(struct scenario *s) {
  struct actor *owner = start(s, OWNER, 0, 0);
  uint64_t q = owner ? open_queue(s, owner) : 0;
  if (!q || !advance(s, owner, 1))
    return 0;
  struct actor *a = receiver(s, q, 1);
  if (!a)
    return 0;
  check("waiting", a->data.phase == 1);
  if (!release(s, owner) || !finish(s))
    return 0;
  check("receive", a->data.result[0]);
  check("intact", intact(a));
  check("stale.send", a->data.result[1]);
  check("stale.recv", a->data.result[2]);
  check("stale.destroy", oslab_mq_destroy(0, q));

  /* 此时仍可读退出者的用户空间，却不能再以它的身份操作队列。 */
  uint64_t live = open_queue(s, NULL);
  if (!live)
    return 0;
  uint64_t extra = UINT64_MAX;
  int rc = oslab_mq_create(owner->id, &extra);
  check("exited.create", rc);
  check("exited.out", extra == 0);
  if (rc == 0 && oslab_mq_destroy(owner->id, extra) != 0)
    s->dirty = 1;
  struct oslab_mq_message m = {0};
  check("exited.send", oslab_mq_send(owner->id, live, &m));
  check("exited.destroy", oslab_mq_destroy(owner->id, live));
  if (!join(s, owner))
    return 0;
  check("joined.send", oslab_mq_send(owner->id, live, &m));
  check("joined.destroy", oslab_mq_destroy(0, q));
  return 1;
}

#else
static int completion(struct scenario *s, int cancel) {
  struct actor *owner = start(s, cancel ? CANCEL : RESERVATION, 0, 0);
  uint64_t q = owner ? open_queue(s, owner) : 0;
  struct actor *child = q ? start(s, CHILD, 0, 0) : NULL;
  if (!child)
    return 0;
  int rc = oslab_task_bind_completion(owner->id, q, child->id);
  if (!check("bind", rc))
    return fail(s, "为父任务的空队列绑定子任务失败", rc);

  /* 让父任务先试发或删除队列。回收子任务以后，才让父任务领取结果。 */
  if (!advance(s, owner, 1) || !release(s, child) || !join(s, child) || !release(s, owner) ||
      !finish(s))
    return 0;
  const int64_t *r = owner->data.result;
  if (cancel) {
    check("destroy", r[0]);
    check("reuse", next_generation(q, r[1]));
    check("stale.recv", r[2]);
    check("intact", intact(owner));
    if (r[1] <= 0 || !check("send", first_error(r + 10, 16)))
      return 1;
    check("full", r[3]);
    if (!check("receive", first_error(r + 32, 16)))
      return 1;
    sequence(owner, 16, 1);
    check("close", r[4]);
  } else {
    check("other", r[0] > 0 && (uint64_t)r[0] != q);
    check("forge", r[1]);
    check("close", r[2]);
    check("reserved.send", r[3]);
    check("reserved.null", r[4]);
    check("reserved.recv", r[5]);
    check("reserved.again", r[6]);
    check("ready.recv", r[7]);
    if (!check("ready.send", r[8]))
      return 1;
    check("receive", r[9]);
    struct oslab_mq_record expected = {
        .kind = 2, .source_task_id = child->id, .completion_status = 23, .completion_reason = 1};
    check("completion", difference(&owner->data.received[0], &expected, 0));
    if (!check("ordinary.send", r[10]))
      return 1;
    check("ordinary.recv", r[11]);
    check("ordinary", ordinary(owner, 1, owner->id, 'A'));
  }
  check("stale.destroy", oslab_mq_destroy(0, q));
  return 1;
}
#endif

static void run_queue(unsigned index, int rust) {
  static const char *const ids[] = {
      "mq.fifo",           "mq.capacity",   "mq.competing-receivers",    "mq.bad-pointer",
      "mq.delete-waiters", "mq.owner-exit", "mq.completion-reservation", "mq.completion-cancel"};
  oslab_judge_case_begin(MQ_LAB, MQ_GROUP, ids[index - 1], NULL, rust ? "Rust" : "C", "main");
  const char *blocked = oslab_judge_core_services_block_reason();
  if (blocked) {
    oslab_judge_case_incomplete("PREREQUISITE", blocked);
    return;
  }
  const char *path =
      rust ? MQ_INPUT_PREFIX "/rust/actor-rust.elf" : MQ_INPUT_PREFIX "/c/actor-c.elf";
  struct scenario *s = oslab_heap_alloc(sizeof *s, 16);
  size_t limit = 1048576;
  uint8_t *elf = oslab_heap_alloc(limit, 16);
  int64_t bytes = elf ? oslab_course_input_copy(path, elf, limit) : -1;
  if (!s || bytes <= 0) {
    oslab_heap_free(elf);
    oslab_heap_free(s);
    oslab_judge_case_incomplete("INVALID", "无法从课程输入区取出消息队列程序");
    return;
  }
  memset(s, 0, sizeof *s);
  s->elf = elf;
  s->bytes = bytes;
  s->va = rust ? RUST_WORK_VA : C_WORK_VA;
#if MQ_LAB == 8
  static int (*const cases[])(struct scenario *) = {fifo,        capacity,       competing,
                                                    bad_pointer, delete_waiters, owner_exit};
  int complete = cases[index - 1](s);
#else
  int complete = completion(s, index == 8);
#endif
  for (unsigned i = 0; i < s->created; ++i) {
    struct actor *a = &s->tasks[i];
    if (a->ended && !a->joined && !join(s, a))
      complete = 0;
  }
  unsigned cleaned = 0;
  for (unsigned i = s->count; i > 0; --i) {
    int rc = oslab_mq_destroy(0, s->held[i - 1]);
    if (rc)
      oslab_judge_signed_fact("cleanup_return", rc);
    else
      ++cleaned;
  }
  if (s->dirty || s->created != s->joined || cleaned != s->count)
    oslab_judge_core_services_stop("前一个用例还有未回收的任务或队列。修好后重新启动内核再测。");
  if (complete) {
    check("tasks.created", s->created);
    check("tasks.joined", s->joined);
    check("tasks.normal", s->normal);
    check("tasks.status", s->statuses);
    check("cleanup.queues", cleaned);
    oslab_judge_case_end();
  } else {
    oslab_judge_case_incomplete(s->error == -OSLAB_ENOSYS ? "UNIMPLEMENTED" : "FAIL", s->detail);
  }
  oslab_heap_free(elf);
  oslab_heap_free(s);
}
