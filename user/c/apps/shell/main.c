/* SPDX-License-Identifier: MIT */
#include "oslab/shell_parser.h"
#include "oslab/output.h"
#include "oslab/mq.h"
#include "oslab/spawn.h"

/* 内核按原样交付按键。shell 在这里回显和编辑命令，editor 有自己的按键规则。 */
static int read_line(char *line, uint64_t capacity, uint64_t *length) {
  /* 回车常送来 CR，脚本也会送来 LF 或 CRLF。收到 CR 就提交命令。
   * 等下次读到字符，再决定要不要略过 LF，免得单独的 CR 让 shell 一直等。 */
  static int after_cr = 0;
  uint64_t used = 0;
  int overflow = 0;
  for (;;) {
    char byte;
    int64_t count = oslab_sys_read(0, &byte, 1);
    if (count < 0) return -1;
    if (count == 0) return 0;
    if (after_cr) {
      after_cr = 0;
      if (byte == '\n') continue;
    }
    if (byte == '\r' || byte == '\n') {
      after_cr = byte == '\r';
      if (!oslab_write_text("\n")) return -1;
      break;
    }
    if (byte == '\b' || byte == '\x7f') {
      /* 溢出后无法还原整行。读到回车再报错。 */
      if (used != 0 && !overflow) {
        --used;
        if (!oslab_write_text("\b \b")) return -1;
      }
      continue;
    }
    /* 三种空白分隔符都显示为一个空格，删除时也只退一列。 */
    if (byte == '\t' || byte == '\v' || byte == '\f') byte = ' ';
    /* 为解析器随后写入的字符串结尾预留一个字节。 */
    if (used + 1 < capacity) line[used++] = byte;
    else overflow = 1;
    if (!oslab_write_all(&byte, 1)) return -1;
  }
  *length = used;
  return overflow ? 2 : 1;
}

static const char *parse_error(enum oslab_shell_result result) {
  switch (result) {
    case OSLAB_SHELL_BAD_NAME:
      return "shell: invalid program name\n";
    case OSLAB_SHELL_TOO_MANY_ARGS:
    case OSLAB_SHELL_ARG_TOO_LONG:
    case OSLAB_SHELL_ARG_BYTES:
      return "shell: argument limit exceeded\n";
    default:
      return "shell: invalid command syntax\n";
  }
}

static const char *spawn_error(int64_t status) {
  switch (status) {
    case -OSLAB_ENOENT: return "program not found";
    case -OSLAB_ENOEXEC: return "invalid ELF";
    case -OSLAB_ENOMEM: return "no memory or task slot";
    case -OSLAB_EBUSY: return "queue or foreground busy";
    case -OSLAB_EIDRM: return "completion queue removed";
    case -OSLAB_EPERM: return "not the queue owner";
    case -OSLAB_E2BIG: return "argument limit exceeded";
    case -OSLAB_ENAMETOOLONG: return "name or argument too long";
    case -OSLAB_EFAULT: return "unreadable name or argument";
    case -OSLAB_EINVAL: return "invalid spawn argument";
    case -OSLAB_EOVERFLOW: return "spawn overflow";
    case -OSLAB_ENOSYS: return "spawn not implemented";
    default: return "spawn failed";
  }
}

/* 保留内核给的负数。即使还没实现完 spawn，也能在串口上读到实际返回值。 */
static int report_spawn_error(int64_t status) {
  static const char prefix[] = "shell: ";
  char line[80];
  const char *why = spawn_error(status);
  uint64_t n = sizeof(prefix) - 1;
  oslab_memcpy(line, prefix, n);
  /* 最多还要写 19 位十进制数字，加上空格、括号、负号和换行。 */
  uint64_t length = oslab_strlen(why);
  if (n + length + 24 > sizeof(line)) return 0;
  oslab_memcpy(line + n, why, length);
  n += length;
  line[n++] = ' ';
  line[n++] = '(';
  line[n++] = '-';
  char digits[20];
  unsigned count = 0;
  uint64_t magnitude = 0 - (uint64_t)status;
  do {
    digits[count++] = (char)('0' + magnitude % 10);
    magnitude /= 10;
  } while (magnitude);
  while (count) line[n++] = digits[--count];
  line[n++] = ')';
  line[n++] = '\n';
  return oslab_write_all(line, n);
}

static int valid_completion(const struct oslab_mq_record *event,
                            uint64_t child_id) {
  if (!oslab_mq_is_completion(event) || event->payload_length != 0 ||
      event->source_task_id != child_id || event->reserved_zero != 0)
    return 0;
  for (uint64_t i = 0; i < sizeof(event->payload); ++i)
    if (event->payload[i] != 0) return 0;
  if (event->completion_reason == OSLAB_MQ_COMPLETION_REASON_NORMAL_EXIT)
    return event->completion_status >= 0 && event->completion_status <= 255;
  return event->completion_reason == OSLAB_MQ_COMPLETION_REASON_TASK_TRAP &&
         event->completion_status == OSLAB_SPAWN_TASK_TRAP_COMPLETION_STATUS;
}

int main(void) {
  static struct oslab_shell_command command;
  int64_t queue_id = oslab_sys_mq_create();
  if (queue_id <= 0) {
    (void)oslab_write_text("shell: completion queue unavailable\n");
    return 1;
  }

  for (;;) {
    if (!oslab_write_text("oslab> ")) return 1;
    uint64_t length = 0;
    int input = read_line(command.line, sizeof(command.line), &length);
    if (input == 0) return 0;
    if (input < 0) {
      (void)oslab_write_text("shell: input error\n");
      return 1;
    }
    if (input == 2) {
      if (!oslab_write_text("shell: command line too long\n")) return 1;
      continue;
    }

    enum oslab_shell_result parsed = oslab_shell_parse(&command, length);
    if (parsed == OSLAB_SHELL_EMPTY) continue;
    if (parsed == OSLAB_SHELL_EXIT) return 0;
    if (parsed != OSLAB_SHELL_SPAWN) {
      if (!oslab_write_text(parse_error(parsed))) return 1;
      continue;
    }

    int64_t child_id = oslab_sys_spawn(
        command.program_name, command.program_name_length,
        command.argument_count == 0 ? 0 : command.arguments,
        command.argument_count + 1, (uint64_t)queue_id);
    if (child_id < 0) {
      if (!report_spawn_error(child_id)) return 1;
      continue;
    }

    /* 子任务接管了 fd 0。只有收到它的完成记录，我们才能再读键盘。 */
    struct oslab_mq_record event;
    if (child_id == 0 || oslab_sys_mq_recv((uint64_t)queue_id, &event) != 0 ||
        !valid_completion(&event, (uint64_t)child_id)) {
      (void)oslab_write_text("shell: invalid completion event\n");
      return 1;
    }
    if (event.completion_reason == OSLAB_MQ_COMPLETION_REASON_TASK_TRAP &&
        !oslab_write_text("shell: program stopped by a trap\n"))
      return 1;
  }
}
