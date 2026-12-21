/* 被动评判输出编码：只发送真实检查事实，不选择用例、不等待宿主。
 * 所有格式化与断言公开；辅助obj只提供单字节TX，不读取UART输入。 */
#include "protocol.h"
#include "catalog-data.h"

static uint64_t next_attempt;
static uint64_t attempt, checks;
static int active, failed;
static int terminal_silent;
static uint64_t output_index, capture_index;
static int output_open;
/* 首个错误只缓存已编码的差异说明，不保存学生对象或私有结构。
 * 定长存储由课程自己持有，不申请受测普通页或内核堆。 */
static char first_difference[512];
static unsigned difference_bytes;
static const char *current_case, *current_phase, *current_variant;
static unsigned check_first, check_limit;
static unsigned sample_counts[sizeof catalog_checks / sizeof *catalog_checks];

static void put(char c) {
  if (!terminal_silent)
    oslab_judge_aux_uart_put((uint8_t)c);
}
static void text(const char *s) {
  if (s)
    while (*s)
      put(*s++);
}
static void u64(uint64_t n) {
  char digits[20];
  unsigned count = 0;
  do {
    digits[count++] = (char)('0' + n % 10);
    n /= 10;
  } while (n);
  while (count)
    put(digits[--count]);
}
static void i64(int64_t n) {
  if (n < 0) {
    put('-');
    /* 先转无符号再取补码绝对值，INT64_MIN不触发有符号溢出。 */
    u64(UINT64_C(0) - (uint64_t)n);
  } else
    u64((uint64_t)n);
}
static int same(const char *a, const char *b) {
  if (!a || !b)
    return a == b;
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}
static const struct catalog_check *catalog_check(const char *id) {
  for (unsigned i = check_first; i < check_limit; ++i) {
    const struct catalog_check *c = &catalog_checks[i];
    if (same(c->case_id, current_case) && same(c->phase, current_phase) &&
        same(c->variant, current_variant) && same(c->id, id)) return c;
  }
  return 0;
}
int64_t oslab_judge_expected(const char *id) {
  const struct catalog_check *c = catalog_check(id);
  return c ? (int64_t)c->number : 0;
}
const char *oslab_judge_label(const char *id) {
  const struct catalog_check *c = catalog_check(id);
  return c ? c->label : "未登记检查";
}
static void quoted(const char *s) {
  static const char hex[] = "0123456789abcdef";
  put('"');
  if (s)
    while (*s) {
      uint8_t c = (uint8_t)*s++;
      if (c == '"' || c == '\\') {
        put('\\');
        put((char)c);
      } else if (c < 32) {
        text("\\u00");
        put(hex[c >> 4]);
        put(hex[c & 15]);
      } else
        put((char)c);
    }
  put('"');
}
static void prefix(const char *event) {
  text("@@OSLAB-JUDGE {\"schema_version\":2,\"event\":");
  quoted(event);
  text(",\"attempt\":");
  u64(attempt);
}
static void finish(void) { text("}\n"); }

/* 以完整UTF-8字节组截取说明，避免定长首错缓冲生成半个汉字。
 * 超长细节的完整值仍已随check发送，end仅保留有限首错摘要。 */
static void remember_text(const char *s) {
  if (!s)
    s = "<空指针>";
  while (*s) {
    unsigned width = 1;
    uint8_t c = (uint8_t)*s;
    if ((c & 0xe0) == 0xc0)
      width = 2;
    else if ((c & 0xf0) == 0xe0)
      width = 3;
    else if ((c & 0xf8) == 0xf0)
      width = 4;
    if (difference_bytes + width >= sizeof first_difference)
      break;
    unsigned copied = 0;
    while (copied < width && *s) {
      first_difference[difference_bytes++] = *s++;
      ++copied;
    }
  }
  first_difference[difference_bytes] = 0;
}
static void remember_u64(uint64_t n) {
  char digits[21];
  unsigned count = 0;
  do {
    digits[count++] = (char)('0' + n % 10);
    n /= 10;
  } while (n);
  while (count) {
    char one[2] = {digits[--count], 0};
    remember_text(one);
  }
}
static void remember_i64(int64_t n) {
  if (n < 0) {
    remember_text("-");
    remember_u64(UINT64_C(0) - (uint64_t)n);
  } else
    remember_u64((uint64_t)n);
}
static int start_check(const char *id, const char *label) {
  if (!active) {
    /* 孤立记录明确交给被动parser判INVALID，不把调用错误冒充功能FAIL。 */
    prefix("end");
    text(",\"status\":\"INVALID\",\"checks\":0,\"detail\":");
    quoted("没有活动case时调用检查");
    finish();
    return 0;
  }
  ++checks;
  prefix("check");
  text(",\"check_id\":");
  quoted(id);
  text(",\"label\":");
  quoted(label);
  return 1;
}
static void emit_end(const char *status, const char *detail) {
  prefix("end");
  text(",\"status\":");
  quoted(status);
  text(",\"checks\":");
  u64(checks);
  text(",\"detail\":");
  quoted(detail);
  finish();
  active = 0;
}

void oslab_judge_case_begin(unsigned lab, const char *group, const char *id,
                            const char *name, const char *variant,
                            const char *phase) {
  if (active)
    emit_end("INVALID", "前一case尚未结束就开始下一case");
  current_case = id;
  current_phase = phase && *phase ? phase : "main";
  current_variant = variant && *variant ? variant : "default";
  check_first = check_limit = 0;
  for (unsigned i = 0; i < sizeof catalog_checks / sizeof *catalog_checks; ++i) {
    if (!same(catalog_checks[i].case_id, id)) continue;
    if (check_limit == 0) check_first = i;
    check_limit = i + 1;
  }
  for (unsigned i = check_first; i < check_limit; ++i) sample_counts[i] = 0;
  for (unsigned i = 0; i < sizeof catalog_cases / sizeof *catalog_cases; ++i)
    if (same(id, catalog_cases[i].id)) name = catalog_cases[i].name;
  attempt = ++next_attempt;
  checks = 0;
  output_index = 0;
  capture_index = 0;
  output_open = 0;
  failed = 0;
  active = 1;
  difference_bytes = 0;
  first_difference[0] = 0;
  /* 学生前一段输出可能没有换行；由课程入口为自己的begin建立行首。
   * 只在测试用例开始时补LF，不能在prefix中补，否则会混入精确输出窗口。 */
  put('\n');
  prefix("begin");
  text(",\"lab\":");
  u64(lab);
  text(",\"group\":");
  quoted(group);
  text(",\"case_id\":");
  quoted(id);
  text(",\"name\":");
  quoted(name);
  text(",\"variant\":");
  quoted(variant && *variant ? variant : "default");
  text(",\"phase\":");
  quoted(phase && *phase ? phase : "main");
  finish();
}
int oslab_judge_check_i64(const char *id, const char *label, int64_t expected,
                          int64_t actual) {
  const struct catalog_check *c = catalog_check(id);
  if (c) { label = c->label; if (!c->measured) expected = (int64_t)c->number; }
  if (!start_check(id, label))
    return 0;
  text(",\"expected\":");
  i64(expected);
  text(",\"actual\":");
  i64(actual);
  finish();
  if (expected != actual && !failed) {
    remember_text(label);
    remember_text("：预期 ");
    remember_i64(expected);
    remember_text("，实际 ");
    remember_i64(actual);
  }
  failed |= expected != actual;
  return expected == actual;
}
int oslab_judge_check_u64(const char *id, const char *label, uint64_t expected,
                          uint64_t actual) {
  const struct catalog_check *c = catalog_check(id);
  if (c) { label = c->label; if (!c->measured) expected = c->number; }
  if (!start_check(id, label))
    return 0;
  text(",\"expected\":");
  u64(expected);
  text(",\"actual\":");
  u64(actual);
  finish();
  if (expected != actual && !failed) {
    remember_text(label);
    remember_text("：预期 ");
    remember_u64(expected);
    remember_text("，实际 ");
    remember_u64(actual);
  }
  failed |= expected != actual;
  return expected == actual;
}
int oslab_judge_sample_i64(const char *id, int64_t actual) {
  const struct catalog_check *base = catalog_check(id);
  if (!base) { emit_end("INVALID", "逐次检查没有公开登记"); return 0; }
  unsigned ordinal = ++sample_counts[base-catalog_checks];
  char name[128], digits[12]; unsigned n=0, count=0;
  while (*id && n<110) name[n++]=*id++;
  name[n++]='.';
  do { digits[count++]=(char)('0'+ordinal%10); ordinal/=10; } while (ordinal);
  while (count) name[n++]=digits[--count];
  name[n]=0;
  const struct catalog_check *step = catalog_check(name);
  if (!step) { emit_end("INVALID", "逐次检查超过公开序列"); return 0; }
  return oslab_judge_check_i64(name, step->label, (int64_t)step->number, actual);
}
int oslab_judge_check_text(const char *id, const char *label,
                           const char *expected, const char *actual) {
  const struct catalog_check *c = catalog_check(id);
  if (c) { label = c->label; if (!c->measured) expected = c->text; }
  if (!start_check(id, label))
    return 0;
  int matched = same(expected, actual);
  text(",\"expected\":");
  quoted(expected ? expected : "<空指针>");
  text(",\"actual\":");
  quoted(actual ? actual : "<空指针>");
  finish();
  if (!matched && !failed) {
    remember_text(label);
    remember_text("：预期 ");
    remember_text(expected);
    remember_text("，实际 ");
    remember_text(actual);
  }
  failed |= !matched;
  return matched;
}
void oslab_judge_case_end(void) {
  if (!active) {
    emit_end("INVALID", "没有活动case时调用结束");
    return;
  }
  if (!checks)
    emit_end("INVALID", "本测试用例没有任何实际检查");
  else
    emit_end(failed ? "FAIL" : "PASS", failed ? first_difference : "");
}
void oslab_judge_case_incomplete(const char *status, const char *detail) {
  if (!same(status, "FAIL") && !same(status, "UNIMPLEMENTED") &&
      !same(status, "PREREQUISITE") && !same(status, "INVALID")) {
    status = "INVALID";
    detail = "未完成接口收到非许可状态";
  }
  if (!active) {
    status = "INVALID";
    /* 启动时缺失正常接口也没有活动用例；保留具体原因供串口与宿主说明。 */
    if (!detail || !*detail)
      detail = "没有活动case时报告未完成";
  }
  emit_end(status, detail);
}
void oslab_judge_input_uart(const uint8_t *bytes, uint64_t length) {
  static const char hex[] = "0123456789abcdef";
  prefix("input");
  text(",\"device\":\"uart\",\"hex\":\"");
  for (uint64_t i = 0; i < length; ++i) {
    put(hex[bytes[i] >> 4]);
    put(hex[bytes[i] & 15]);
  }
  text("\"");
  finish();
}
void oslab_judge_uart_window(const uint8_t *expected, uint64_t length) {
  static const char hex[] = "0123456789abcdef";
  if (!active) {
    emit_end("INVALID", "没有活动case时打开UART窗口");
    return;
  }
  prefix("uart_window");
  text(",\"expected_hex\":\"");
  for (uint64_t i = 0; i < length; ++i) {
    put(hex[expected[i] >> 4]);
    put(hex[expected[i] & 15]);
  }
  text("\",\"terminal\":true");
  finish();
  /* 描述的LF是最后一个辅助字节；不得调用辅助flush，也不在此关机。
   * 宿主以真实剩余payload和自然退出完成uart.bytes/uart.shutdown检查。 */
  terminal_silent = 1;
}

void oslab_judge_output_begin(void) {
  if (!active || output_open) {
    emit_end("INVALID", "输出窗口缺活动case或发生嵌套");
    return;
  }
  output_open = 1;
  ++output_index;
  const char *expected = 0;
  for (unsigned i = 0; i < sizeof catalog_outputs / sizeof *catalog_outputs; ++i) {
    const struct catalog_output *o = &catalog_outputs[i];
    if (same(o->case_id,current_case) && same(o->phase,current_phase) &&
        same(o->variant,current_variant) && o->index == output_index) expected = o->hex;
  }
  if (!expected) {
    emit_end("INVALID", "输出窗口没有公开预期");
    return;
  }
  prefix("output_begin");
  text(",\"index\":"); u64(output_index);
  text(",\"expected_hex\":\"");
  text(expected);
  text("\""); finish();
}
void oslab_judge_observe_begin(const char *oracle, const char *variant) {
  if (!active || output_open) {
    emit_end("INVALID", "观察窗口缺活动case或发生嵌套");
    return;
  }
  output_open = 1;
  prefix("observe_begin");
  text(",\"index\":"); u64(++output_index);
  text(",\"oracle\":"); quoted(oracle);
  text(",\"variant\":"); quoted(variant);
  finish();
}
void oslab_judge_output_end(void) {
  if (!active || !output_open) {
    emit_end("INVALID", "没有活动输出窗口时调用结束");
    return;
  }
  /* 不补换行、不补flush。精确边界可紧接无换行的负载，宿主按字节找边界。
   * 该check由宿主取得真实值，guest不自报内容正确；end.checks包含此项。 */
  prefix("output_end"); text(",\"index\":"); u64(output_index); finish();
  ++checks;
  output_open = 0;
}

/* 截图的真实像素由宿主只读oracle形成一条检查；目标仅声明本次正常
 * 输出所需的旁路观察。无论像素对错，公共启动层都发送相同的C确认。 */
void oslab_judge_capture(const char *pattern, uint32_t width, uint32_t height) {
  if (!active || output_open) {
    emit_end("INVALID", "截图必须处于普通活动case，不能嵌入输出窗口");
    return;
  }
  prefix("graphics_capture");
  text(",\"index\":"); u64(++capture_index);
  text(",\"pattern\":"); quoted(pattern);
  text(",\"width\":"); u64(width);
  text(",\"height\":"); u64(height);
  finish();
  ++checks;
}
void oslab_judge_input_key(uint32_t code, uint32_t down, uint32_t pairs) {
  prefix("input"); text(",\"device\":\"keyboard\",\"code\":"); u64(code);
  text(",\"down\":"); u64(down);
  text(",\"pairs\":"); u64(pairs); finish();
}

void oslab_judge_input_uart_after(const uint8_t *marker, uint64_t marker_length,
                                 const uint8_t *bytes, uint64_t length) {
  static const char hex[] = "0123456789abcdef";
  prefix("input"); text(",\"device\":\"uart\",\"after_hex\":\"");
  for (uint64_t i=0;i<marker_length;++i) {put(hex[marker[i]>>4]);put(hex[marker[i]&15]);}
  text("\",\"hex\":\"");
  for (uint64_t i=0;i<length;++i) {put(hex[bytes[i]>>4]);put(hex[bytes[i]&15]);}
  text("\"");finish();
}
