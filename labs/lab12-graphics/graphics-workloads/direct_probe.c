/* 每次启动只做 argv[1] 指定的一件事。屏幕和键盘都经由图形用户库访问。 */
#define OSLAB_ENABLE_GRAPHICS_V1 1
#include "result.h"
#include <oslab/graphics.h>
#include <oslab/syscall.h>
volatile struct graphics_result oslab_graphics_result;
static uint8_t frame[1280u * 720u * 4u];
static const char signature[] __attribute__((used)) = "OSLab普通图形用户负载";
static void fill(unsigned kind, unsigned w, unsigned h) {
  for (unsigned y = 0; y < h; ++y)
    for (unsigned x = 0; x < w; ++x) {
      unsigned r = 0, g = 0, b = 255;
      if (kind == 1)
        r = g = b = ((x / 8 + y / 8) & 1) ? 255 : 0;
      if (kind == 2) {
        r = b = 128;
        g = 0;
      }
      if (kind == 3) {
        if (!y) {
          r = 255;
          g = b = 0;
        } else if (y == h - 1) {
          r = g = 0;
          b = 255;
        } else if (!x) {
          r = b = 0;
          g = 255;
        } else if (x == w - 1)
          r = g = b = 255;
        else {
          r = 16;
          g = 32;
          b = 48;
        }
      }
      unsigned at = (y * w + x) * 4;
      frame[at] = b;
      frame[at + 1] = g;
      frame[at + 2] = r;
      frame[at + 3] = 255;
    }
}
/* 返回调用结果。库用 -1 和正 errno 表示的失败在此重新记为负错误码。 */
static int64_t submitted(const uint8_t *pixels, uint64_t bytes, uint32_t w,
                         uint32_t h) {
  int rc = oslab_graphics_display_submit(pixels, bytes, w, h, 1);
  return rc == -1 ? -oslab_graphics_errno : rc;
}

/* 从正方形改成一张窄图、再改成一张扁图。在原数组里只放 3 * 20 个像素。 */
static int64_t stripes(unsigned width, unsigned height) {
  for (unsigned y = 0; y < height; ++y) {
    for (unsigned x = 0; x < width; ++x) {
      unsigned component = width == 3 ? x : y;
      uint8_t *pixel = frame + (y * width + x) * 4;
      pixel[0] = component == 0 ? 255 : 0;
      pixel[1] = component == 1 ? 255 : 0;
      pixel[2] = component == 2 ? 255 : 0;
      pixel[3] = 255;
    }
  }
  return submitted(frame, width * height * 4, width, height);
}

static void wait_for_capture(unsigned number) {
  oslab_graphics_result.phase = number;
  while (oslab_graphics_result.command < number)
    oslab_sys_yield();
}

static int display(unsigned mode) {
  unsigned w = mode == 2 ? 1 : mode == 3 ? 1280 : 64;
  unsigned h = mode == 2 ? 1 : mode == 3 ? 720 : 64;
  fill(mode, w, h);
  const uint8_t *pointer = frame;
  uint64_t length = (uint64_t)w * h * 4;
  unsigned format = 1;
  if (mode >= 10) {
    w = h = 64;
    length = 16384;
    switch (mode - 10) {
    case 0:
      format = 2;
      break;
    case 1:
      --length;
      break;
    case 2:
      ++length;
      break;
    case 3:
      w = 0;
      h = 1;
      length = 0;
      break;
    case 4:
      w = 1;
      h = 0;
      length = 0;
      break;
    case 5:
      w = 1281;
      h = 1;
      length = 5124;
      break;
    case 6:
      w = 1;
      h = 721;
      length = 2884;
      break;
    case 7:
      oslab_graphics_result.original = submitted(frame, 16384, 64, 64);
      w = h = 1;
      length = 4;
      pointer = (void *)0x3fffff0000ULL;
      break;
    }
  }
  oslab_graphics_result.returned =
      oslab_graphics_display_submit(pointer, length, w, h, format);
  oslab_graphics_result.error = oslab_graphics_errno;
  if (mode == 17) {
    oslab_graphics_result.partial = submitted((void *)0x3ffffefffcULL, 8, 2, 1);
    oslab_graphics_result.wrapped =
        submitted((void *)(UINT64_MAX - 3), 4, 1, 1);
  }
  if (mode == 2) {
    wait_for_capture(1);
    oslab_graphics_result.narrow = stripes(3, 20);
    wait_for_capture(2);
    oslab_graphics_result.short_frame = stripes(20, 3);
    oslab_graphics_result.phase = 3;
    return 0;
  }
  if (mode == 8) {
    wait_for_capture(1);
    oslab_graphics_result.returned =
        oslab_graphics_display_submit(pointer, length, w, h, format);
    oslab_graphics_result.error = oslab_graphics_errno;
    mode = 0;
  }
  if (mode == 0) {
    /* 让改红和逐字节读回在优化编译后仍然发生。 */
    volatile uint8_t *source = frame;
    for (unsigned i = 0; i < 16384; i += 4) {
      source[i] = 0;
      source[i + 1] = 0;
      source[i + 2] = 255;
      source[i + 3] = 255;
    }
    oslab_graphics_result.unchanged = 1;
    for (unsigned i = 0; i < 16384; i += 4)
      if (source[i] || source[i + 1] || source[i + 2] != 255 ||
          source[i + 3] != 255)
        oslab_graphics_result.unchanged = 0;
  }
  oslab_graphics_result.phase = 2;
  return 0;
}
static struct oslab_graphics_event edge[8]
    __attribute__((section(".input_edge"), aligned(16)));

static int64_t read_events(struct oslab_graphics_event *out, uint64_t capacity,
                           uint64_t flags) {
  int64_t n = oslab_graphics_input_read(out, capacity, flags);
  return n == -1 ? -oslab_graphics_errno : n;
}

static void check_empty(struct oslab_graphics_event *events) {
  oslab_graphics_result.empty_bad_address =
      read_events((void *)0x3fffff0000ULL, 16, 0);
  oslab_graphics_result.capacity_zero = read_events(events, 0, 0);
  oslab_graphics_result.capacity_large = read_events(events, 17, 0);
  oslab_graphics_result.capacity_overflow =
      read_events(events, UINT64_C(1) << 60, 0);
  oslab_graphics_result.flags = read_events(events, 16, 1);
}

/* 按键已送到设备。试读失败后，原来的按下和释放还要能在有效地址读回。 */
static void check_pending(struct oslab_graphics_event *events) {
  volatile uint8_t *bytes = (volatile uint8_t *)edge;
  for (unsigned i = 0; i < sizeof edge; ++i)
    bytes[i] = 0xa5;
  for (unsigned i = 0; i < 1024; ++i) {
    oslab_graphics_result.key_range = read_events(edge, 16, 0);
    if (oslab_graphics_result.key_range != 0)
      break;
    oslab_sys_yield();
  }
  oslab_graphics_result.key_sentinel = 1;
  for (unsigned i = 0; i < sizeof edge; ++i)
    if (bytes[i] != 0xa5)
      oslab_graphics_result.key_sentinel = 0;
  oslab_graphics_result.key_wrapped =
      read_events((void *)(UINT64_MAX - 15), 16, 0);
  oslab_graphics_result.key_one = read_events(events, 1, 0);
}

static int sleep_peer(void) {
  struct oslab_sys_timespec delay = {0, 1000000};
  for (unsigned i = 0; i < 32; ++i) {
    int64_t rc = oslab_sys_sleep(&delay, 0);
    if (rc) {
      oslab_graphics_result.returned = rc;
      oslab_graphics_result.phase = 2;
      return 1;
    }
    ++oslab_graphics_result.calls;
  }
  oslab_graphics_result.phase = 2;
  return 0;
}

static int empty_input(void) {
  struct oslab_graphics_event events[16];
  for (unsigned i = 0; i < sizeof events; ++i)
    ((uint8_t *)events)[i] = 0xa5;
  oslab_graphics_result.unchanged = 1;
  oslab_graphics_result.phase = 1;
  check_empty(events);
  do {
    int64_t n = read_events(events, 16, 0);
    ++oslab_graphics_result.calls;
    oslab_graphics_result.returned = n;
    if (n)
      oslab_graphics_result.unchanged = 0;
    for (unsigned i = 0; i < sizeof events; ++i)
      if (((uint8_t *)events)[i] != 0xa5)
        oslab_graphics_result.unchanged = 0;
    if (n < 0)
      return 2;
  } while (!oslab_graphics_result.command);
  oslab_graphics_result.phase = 3;
  return 0;
}

/* 用户事件只按 4 字节对齐。用字节复制，避免以 uint64_t 指针解引用。 */
static void remember(const struct oslab_graphics_event *events, size_t n) {
  volatile struct graphics_result *r = &oslab_graphics_result;
  volatile uint8_t *dst = (volatile uint8_t *)&r->data[2 * r->count];
  const uint8_t *src = (const uint8_t *)events;
  for (size_t j = 0; j < n * sizeof *events; ++j)
    dst[j] = src[j];
  r->count += n;
}

/* 主机已确认按键发完。多读一次检查重复交付，丢了按键也能把已收到的数目交回。 */
static int collect(unsigned wanted, unsigned first_limit) {
  volatile struct graphics_result *r = &oslab_graphics_result;
  struct oslab_graphics_event events[16];
  r->count = 0;
  for (unsigned i = 0; i < 1024; ++i) {
    unsigned limit = i == 0 ? first_limit : 16;
    int64_t n = read_events(events, limit, 0);
    if (limit == 3)
      r->key_three = n;
    r->returned = n;
    if (n < 0 || n > (int64_t)limit || r->count + n > 16)
      return 2;
    if (!n && r->count >= wanted)
      break;
    remember(events, n);
    if (!n)
      oslab_sys_yield();
  }
  return 0;
}

static int key_pair(void) {
  struct oslab_graphics_event events[16];
  check_pending(events);
  return collect(4, 3);
}

static int burst(void) {
  volatile struct graphics_result *r = &oslab_graphics_result;
  struct oslab_graphics_event event;
  /* 每批四次按下和松开，共 16 条。队首两条必须一起读，容量 1 应一直返回 0。 */
  for (unsigned round = 1; round <= 4; ++round) {
    while (r->command < round)
      oslab_sys_yield();
    for (unsigned i = 0; i < 32; ++i) {
      int64_t rc = read_events(&event, 1, 0);
      if (rc && !r->early)
        r->early = rc;
    }
    r->phase = round;
  }
  /* 第 17 次只按下，暂不松开。此时能单独交付的只有溢出标记。 */
  while (r->command < 5)
    oslab_sys_yield();
  for (unsigned i = 0; i < 1024; ++i) {
    int64_t rc = read_events(&event, 1, 0);
    r->returned = rc;
    if (rc == 1)
      remember(&event, 1);
    if (rc)
      break;
    oslab_sys_yield();
  }
  r->phase = 5;
  while (r->command < 6)
    oslab_sys_yield();
  return collect(6, 16);
}

int main(int argc, char **argv) {
  if (argc != 2)
    return 9;
  unsigned mode = 0;
  for (const char *p = argv[1]; *p; ++p)
    mode = mode * 10 + (unsigned)(*p - '0');
  switch (mode) {
  case 4:
    return empty_input();
  case 5:
    return key_pair();
  case 6:
    return burst();
  case 7:
    return sleep_peer();
  default:
    return display(mode);
  }
}
