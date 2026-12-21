/* 实验十二的显示和输入接口。像素按 B、G、R、A 四个字节排列。 */
#ifndef OSLAB_GRAPHICS_ABI_H
#define OSLAB_GRAPHICS_ABI_H
#include <stdint.h>
#define OSLAB_GRAPHICS_EXTENSION_NAMESPACE "oslab.ext.graphics"
#define OSLAB_GRAPHICS_EXTENSION_VERSION "1.0.0"
#define OSLAB_GRAPHICS_EXTENSION_EPOCH UINT64_C(1)
#define OSLAB_GRAPHICS_EXTENSION_REVISION UINT64_C(0)
#define OSLAB_GRAPHICS_SYS_DISPLAY_SUBMIT UINT64_C(1033)
#define OSLAB_GRAPHICS_SYS_INPUT_READ UINT64_C(1034)
#define OSLAB_GRAPHICS_FORMAT_BGRA8888 UINT64_C(1)
#define OSLAB_GRAPHICS_DISPLAY_WIDTH_MIN UINT64_C(1)
#define OSLAB_GRAPHICS_DISPLAY_WIDTH_MAX UINT64_C(1280)
#define OSLAB_GRAPHICS_DISPLAY_HEIGHT_MIN UINT64_C(1)
#define OSLAB_GRAPHICS_DISPLAY_HEIGHT_MAX UINT64_C(720)
#define OSLAB_GRAPHICS_BYTES_PER_PIXEL UINT64_C(4)
#define OSLAB_GRAPHICS_EVENT_SIZE UINT64_C(16)
#define OSLAB_GRAPHICS_EVENT_ALIGN UINT64_C(4)
#define OSLAB_GRAPHICS_INPUT_MAX_RECORDS UINT64_C(16)
#define OSLAB_GRAPHICS_INPUT_SOURCE_SYNTHETIC UINT64_C(0)
#define OSLAB_GRAPHICS_INPUT_SOURCE_KEYBOARD UINT64_C(1)
#define OSLAB_GRAPHICS_INPUT_SOURCE_TABLET UINT64_C(2)
#define OSLAB_GRAPHICS_INPUT_FLAG_OVERFLOW UINT64_C(1)
#define OSLAB_GRAPHICS_INPUT_OVERFLOW_TYPE UINT64_C(65535)
#define OSLAB_GRAPHICS_INPUT_OVERFLOW_CODE UINT64_C(1)
#define OSLAB_GRAPHICS_ERRNO_EINVAL UINT64_C(22)
#define OSLAB_GRAPHICS_ERRNO_EFAULT UINT64_C(14)
#define OSLAB_GRAPHICS_ERRNO_ENOSYS UINT64_C(38)
#define OSLAB_GRAPHICS_ERRNO_EOVERFLOW UINT64_C(75)
#define OSLAB_GRAPHICS_ERRNO_MAX UINT64_C(4095)
#define OSLAB_GRAPHICS_EVENT_TYPE_OFFSET UINT64_C(0)
#define OSLAB_GRAPHICS_EVENT_CODE_OFFSET UINT64_C(2)
#define OSLAB_GRAPHICS_EVENT_VALUE_OFFSET UINT64_C(4)
#define OSLAB_GRAPHICS_EVENT_SOURCE_OFFSET UINT64_C(8)
#define OSLAB_GRAPHICS_EVENT_FLAGS_OFFSET UINT64_C(10)
#define OSLAB_GRAPHICS_EVENT_SEQUENCE_OFFSET UINT64_C(12)
#include <stddef.h>

/* 一个输入事件在内存里占 16 字节，多字节字段按小端序存放。 */
struct oslab_graphics_event {
    uint16_t type;
    uint16_t code;
    int32_t value;
    uint16_t source;
    uint16_t flags;
    uint32_t sequence;
};
_Static_assert(sizeof(struct oslab_graphics_event) == 16, "graphics event size");
_Static_assert(_Alignof(struct oslab_graphics_event) == 4, "graphics event alignment");
_Static_assert(offsetof(struct oslab_graphics_event, type) == 0, "graphics event type offset");
_Static_assert(offsetof(struct oslab_graphics_event, code) == 2, "graphics event code offset");
_Static_assert(offsetof(struct oslab_graphics_event, value) == 4, "graphics event value offset");
_Static_assert(offsetof(struct oslab_graphics_event, source) == 8, "graphics event source offset");
_Static_assert(offsetof(struct oslab_graphics_event, flags) == 10, "graphics event flags offset");
_Static_assert(offsetof(struct oslab_graphics_event, sequence) == 12, "graphics event sequence offset");

#endif /* OSLAB_GRAPHICS_ABI_H */
