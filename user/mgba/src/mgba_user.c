/* SPDX-License-Identifier: MPL-2.0 */
/* mGBA 是一个用户进程。先用 brk 给 ROM 腾出空间，再从 MiniFS 读入。 */
#include <mgba/gba/interface.h>
#include <mgba/internal/arm/arm.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/renderers/video-software.h>
#include <mgba/internal/gba/savedata.h>
#include <mgba/internal/gba/cart/gpio.h>
#include <mgba-util/vfs.h>

#define OSLAB_ENABLE_GRAPHICS_V1 1
#include <oslab/graphics.h>
#include <oslab/syscall.h>
#include <oslab/file.h>
#include <oslab/brk.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ROM_CAPACITY (32U * 1024U * 1024U)
#define SAVE_CAPACITY (128U * 1024U)
/* 卡带时钟按已经画过的帧数前进，起始时间见 freestanding_runtime.c。 */
uint64_t oslab_mgba_elapsed_frames;
static struct ARMCore cpu;
static struct GBA gba;
static struct GBAVideoSoftwareRenderer renderer;
static color_t pixels[GBA_VIDEO_HORIZONTAL_PIXELS * GBA_VIDEO_VERTICAL_PIXELS];
static uint8_t bgra[GBA_VIDEO_HORIZONTAL_PIXELS * GBA_VIDEO_VERTICAL_PIXELS * 4];
static struct oslab_graphics_event input_events[OSLAB_GRAPHICS_INPUT_MAX_RECORDS];
static uint8_t *rom_data;
static size_t rom_bytes;
static size_t rom_position;
static uint8_t save_data[SAVE_CAPACITY];
static uint8_t save_rtc_tail[32];
static size_t save_position;
static size_t save_rtc_tail_length;
static char save_name[49];
static bool save_enabled;
static bool save_failed;

static void say(const char *message) {
    oslab_sys_write(1, message, strlen(message));
}

static int usage(void) {
    say("用法  mgba [文件名] [--frames 帧数]\n"
        "例如  mgba pokemon.gba --frames 50\n"
        "帧数必须是正整数。省略 --frames 时，按 Esc 退出。\n");
    return 4;
}

static int report(const char *message, int status) {
    say(message);
    return status;
}

static bool close_memory(struct VFile *file) {
    (void) file;
    return true;
}

static off_t rom_seek(struct VFile *file, off_t offset, int whence) {
    (void) file;
    off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (off_t) rom_position :
        whence == SEEK_END ? (off_t) rom_bytes : -1;
    if (base < 0 || offset < -base || offset > (off_t) rom_bytes - base) return -1;
    rom_position = (size_t) (base + offset);
    return (off_t) rom_position;
}

static ssize_t rom_read(struct VFile *file, void *buffer, size_t size) {
    (void) file;
    if (size > rom_bytes - rom_position) size = rom_bytes - rom_position;
    memcpy(buffer, rom_data + rom_position, size);
    rom_position += size;
    return (ssize_t) size;
}

static void *rom_map(struct VFile *file, size_t size, int flags) {
    (void) file;
    (void) flags;
    return size <= rom_bytes ? rom_data : NULL;
}

static void unmap_memory(struct VFile *file, void *memory, size_t size) {
    (void) file;
    (void) memory;
    (void) size;
}

static ssize_t rom_size(struct VFile *file) {
    (void) file;
    return (ssize_t) rom_bytes;
}

static struct VFile rom_vf = {
    .close = close_memory, .seek = rom_seek, .read = rom_read,
    .map = rom_map, .unmap = unmap_memory, .size = rom_size,
};

static ssize_t save_size(struct VFile *file) {
    (void) file;
    return SAVE_CAPACITY + save_rtc_tail_length;
}

static off_t save_seek(struct VFile *file, off_t offset, int whence) {
    (void) file;
    off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (off_t) save_position :
        whence == SEEK_END ? save_size(file) : -1;
    if (base < 0 || offset < -base || offset > (off_t) (SAVE_CAPACITY + sizeof(save_rtc_tail)) - base)
        return -1;
    save_position = (size_t) (base + offset);
    return (off_t) save_position;
}

static ssize_t save_read(struct VFile *file, void *buffer, size_t size) {
    (void) file;
    size_t end = SAVE_CAPACITY + save_rtc_tail_length;
    if (save_position >= end) return 0;
    if (size > end - save_position) size = end - save_position;
    size_t first = save_position < SAVE_CAPACITY ? SAVE_CAPACITY - save_position : 0;
    if (first > size) first = size;
    if (first) memcpy(buffer, save_data + save_position, first);
    if (first < size) memcpy((uint8_t *) buffer + first,
        save_rtc_tail + (save_position + first - SAVE_CAPACITY), size - first);
    save_position += size;
    return (ssize_t) size;
}

static ssize_t save_write(struct VFile *file, const void *buffer, size_t size) {
    (void) file;
    size_t end = SAVE_CAPACITY + sizeof(save_rtc_tail);
    if (size > end - save_position) return -1;
    size_t first = save_position < SAVE_CAPACITY ? SAVE_CAPACITY - save_position : 0;
    if (first > size) first = size;
    if (first) memcpy(save_data + save_position, buffer, first);
    if (first < size) memcpy(save_rtc_tail + (save_position + first - SAVE_CAPACITY),
        (const uint8_t *) buffer + first, size - first);
    save_position += size;
    if (save_position > SAVE_CAPACITY + save_rtc_tail_length)
        save_rtc_tail_length = save_position - SAVE_CAPACITY;
    return (ssize_t) size;
}

static void *save_map(struct VFile *file, size_t size, int flags) {
    (void) file;
    (void) flags;
    return size <= SAVE_CAPACITY ? save_data : NULL;
}

static bool save_sync(struct VFile *file, void *memory, size_t size) {
    (void) file;
    if (!save_enabled || size > SAVE_CAPACITY) return false;
    int64_t result = oslab_sys_file_write(save_name, strlen(save_name), memory, size);
    if (result != 0) {
        save_failed = true;
        return false;
    }
    return true;
}

static struct VFile save_vf = {
    .close = close_memory, .seek = save_seek, .read = save_read, .write = save_write,
    .map = save_map, .unmap = unmap_memory,
    .size = save_size, .sync = save_sync,
};

static bool has_signature(const char *signature) {
    size_t length = strlen(signature);
    for (size_t at = 0; at + length <= rom_bytes; ++at) {
        if (memcmp(rom_data + at, signature, length) == 0) return true;
    }
    return false;
}

static int load_rom(const char *name) {
    if (!name) name = "pokemon.gba";
    size_t name_bytes = strlen(name);
    if (name_bytes == 0 || name_bytes > 48) return usage();
    void *memory = oslab_sbrk(ROM_CAPACITY);
    if (memory == (void *) UINTPTR_MAX)
        return report("mGBA 申请 32 MiB 用户堆失败，请检查 brk 和可用页数。\n", 1);
    rom_data = memory;
    memset(rom_data, 0xff, ROM_CAPACITY);
    int64_t bytes = oslab_sys_file_read(name, name_bytes, rom_data, ROM_CAPACITY);
    if (bytes == -OSLAB_ENOENT)
        return report("mGBA 在 MiniFS 中找不到这个文件。请检查文件名和挂载的镜像。\n", 1);
    if (bytes < 0)
        return report("mGBA 读取 ROM 失败，请检查 file_read 和用户堆的映射。\n", 1);

    /* 把已填充 0xff 的缓冲区向上取到 2 的幂，避免 GBALoadROM 再复制整份 ROM。
     * 报给模拟器的是映射长度，MiniFS 里文件的长度仍然不变。 */
    rom_bytes = 1;
    while (rom_bytes < (size_t) bytes) rom_bytes <<= 1;
    if (bytes < 256 || !GBAIsROM(&rom_vf))
        return report("mGBA 无法识别这个文件的 ROM 头。请打开 .gba 文件。\n", 1);
    memcpy(save_name, name, name_bytes + 1);
    if (name_bytes >= 4 && memcmp(name + name_bytes - 4, ".gba", 4) == 0) {
        memcpy(save_name + name_bytes - 4, ".sav", 4);
    } else if (name_bytes <= 44) {
        memcpy(save_name + name_bytes, ".sav", 5);
    } else {
        return report("文件名加上 .sav 后超过 48 字节，请使用较短的名称。\n", 4);
    }
    memset(save_data, 0xff, sizeof(save_data));
    int64_t saved = oslab_sys_file_read(save_name, strlen(save_name), save_data, sizeof(save_data));
    save_enabled = saved >= 0;
    if (!save_enabled)
        say("未读到对应的 .sav 文件。退出 mGBA 后不能保留这次存档。\n");
    say("mGBA 已从 MiniFS 把 ROM 读入用户堆。\n");
    return 0;
}

static int mgba_core_init(void) {
    GBACreate(&gba);
    ARMSetComponents(&cpu, &gba.d, 0, NULL);
    ARMInit(&cpu);
    GBAVideoSoftwareRendererCreate(&renderer);
    renderer.outputBuffer = pixels;
    renderer.outputBufferStride = GBA_VIDEO_HORIZONTAL_PIXELS;
    GBAVideoAssociateRenderer(&gba.video, &renderer.d);
    if (!GBALoadROM(&gba, &rom_vf))
        return report("文件已读入，但 mGBA 无法装入这份 ROM。\n", 1);
    /* 课程版没有桌面前端，从 ROM 中的库标记识别 Flash 和卡带时钟。 */
    if (has_signature("FLASH1M_V")) {
        if (save_enabled) GBALoadSave(&gba, &save_vf);
        GBASavedataForceType(&gba.memory.savedata, SAVEDATA_FLASH1M);
        say("卡带使用 128 KiB Flash。\n");
    }
    if (has_signature("SIIRTC_V")) {
        GBAHardwareInitRTC(&gba.memory.hw);
        say("已启用卡带时钟。\n");
    }
    ARMReset(&cpu);
    return 0;
}

static uint16_t key_bit(uint16_t code) {
    switch (code) {
    case 30: case 44: return 1U << 0; /* A / Z -> GBA A */
    case 48: case 45: return 1U << 1; /* B / X -> GBA B */
    case 14: return 1U << 2;          /* Backspace -> Select */
    case 28: return 1U << 3;          /* Enter -> Start */
    case 106: return 1U << 4;
    case 105: return 1U << 5;
    case 103: return 1U << 6;
    case 108: return 1U << 7;
    case 18: return 1U << 8;          /* E -> R */
    case 16: return 1U << 9;          /* Q -> L */
    default: return 0;
    }
}

int main(int argc, char **argv) {
    const char *name = NULL;
    uint64_t frames = 0;
    int argument = 1;
    if (argument < argc && argv[argument][0] != '-') name = argv[argument++];
    if (argument < argc) {
        if (argument + 2 != argc || strncmp(argv[argument], "--frames", sizeof("--frames")) != 0)
            return usage();
        ++argument;
        for (const char *p = argv[argument]; *p; ++p) {
            if (*p < '0' || *p > '9') return usage();
            unsigned digit = (unsigned) (*p - '0');
            if (frames > (UINT64_MAX - digit) / 10) return usage();
            frames = frames * 10 + digit;
        }
        if (!frames) return usage();
    }
    int result = load_rom(name);
    if (result) return result;
    if (mgba_core_init() != 0) return 1;
    say("在图形窗口按方向键移动，A 或 Z 确认，B 或 X 取消，按 Esc 退出。\n"
        "Enter 对应 Start，Backspace 对应 Select，Q 和 E 对应左右肩键。\n");
    bool quit = false;
    while (!quit) {
        int64_t count = oslab_graphics_input_read(input_events, OSLAB_GRAPHICS_INPUT_MAX_RECORDS, 0);
        if (count < 0)
            return report("mGBA 读取按键失败，请检查 input_read 和键盘初始化。\n", 2);
        for (int64_t i = 0; i < count; ++i) {
            const struct oslab_graphics_event *event = &input_events[i];
            /* 上一批可能丢了一次松键。旧的按下状态不能带到下一批。 */
            if (event->type == OSLAB_GRAPHICS_INPUT_OVERFLOW_TYPE) {
                gba.keysActive = 0;
                continue;
            }
            if (event->source != OSLAB_GRAPHICS_INPUT_SOURCE_KEYBOARD || event->type != 1)
                continue;
            if (event->code == 1 && event->value == 1) quit = true;
            uint16_t bit = key_bit(event->code);
            if (event->value == 1 || event->value == 2) gba.keysActive |= bit;
            else if (event->value == 0) gba.keysActive &= (uint16_t) ~bit;
        }
        if (quit) break;
        uint32_t before = gba.video.frameCounter;
        while (gba.video.frameCounter == before) ARMRunLoop(&cpu);
        ++oslab_mgba_elapsed_frames;
        GBASavedataClean(&gba.memory.savedata, gba.video.frameCounter);
        for (size_t i = 0; i < sizeof(pixels) / sizeof(pixels[0]); ++i) {
            uint32_t native = (uint32_t) pixels[i];
            bgra[i * 4] = (uint8_t) (native >> 16);
            bgra[i * 4 + 1] = (uint8_t) (native >> 8);
            bgra[i * 4 + 2] = (uint8_t) native;
            bgra[i * 4 + 3] = 0xff;
        }
        if (oslab_graphics_display_submit(bgra, sizeof(bgra), GBA_VIDEO_HORIZONTAL_PIXELS,
                GBA_VIDEO_VERTICAL_PIXELS, OSLAB_GRAPHICS_FORMAT_BGRA8888) != 0)
            return report("mGBA 提交画面失败，请检查显示服务和 display_submit。\n", 3);
        if (frames && oslab_mgba_elapsed_frames == frames) break;
    }
    if (save_enabled && gba.memory.savedata.data) {
        if (!save_sync(&save_vf, gba.memory.savedata.data, GBASavedataSize(&gba.memory.savedata))) {
            say("mGBA 无法将存档写回 MiniFS。\n");
            return 5;
        }
        if (save_failed)
            return report("先前有一次存档失败，退出时已重新写入。请在本次开机内读档核对。\n", 5);
        say("已把 Flash 写回 MiniFS。本次开机内可以重新读档。\n");
    }
    return save_failed ? 5 : 0;
}
