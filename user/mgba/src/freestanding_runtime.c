/* SPDX-License-Identifier: MIT
 * mGBA 在 U 态用到的少量 C 库函数。ROM 另放在用户堆里，
 * 文件读写经过系统调用。这里的内存、时间和数学函数只供移植版使用。
 */
#include <mgba/internal/arm/arm.h>
#include <mgba/internal/gba/bios.h>
#include <mgba-util/memory.h>

#include <oslab/syscall.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#define ARENA_BYTES (16U * 1024U * 1024U)
#define ALLOC_MAGIC UINT64_C(0x54323539414c4c4f)

/* 模拟器的小块分配用进程 BSS 中的连续空间。只向前分配，free 不单独回收，
 * 等内核回收这个任务时再统一收回。这里的 16 MiB 和内核堆相互独立。 */
static _Alignas(16) uint8_t arena[ARENA_BYTES];
static size_t arena_used;

struct allocation_header {
    size_t size;
    uint64_t magic;
};

void* memset(void* destination, int value, size_t count) {
    uint8_t* out = destination;
    for (size_t i = 0; i < count; ++i) out[i] = (uint8_t) value;
    return destination;
}

void* memcpy(void* destination, const void* source, size_t count) {
    uint8_t* out = destination;
    const uint8_t* in = source;
    for (size_t i = 0; i < count; ++i) out[i] = in[i];
    return destination;
}

void* memmove(void* destination, const void* source, size_t count) {
    uint8_t* out = destination;
    const uint8_t* in = source;
    /* 左移从头开始，右移从末尾开始，重叠时也不会盖住尚未读取的字节。 */
    if ((uintptr_t) out < (uintptr_t) in) {
        for (size_t i = 0; i < count; ++i) out[i] = in[i];
    } else if ((uintptr_t) out > (uintptr_t) in) {
        while (count) { --count; out[count] = in[count]; }
    }
    return destination;
}

int memcmp(const void* left, const void* right, size_t count) {
    const uint8_t* a = left;
    const uint8_t* b = right;
    for (size_t i = 0; i < count; ++i) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

size_t strlen(const char* text) {
    size_t size = 0;
    while (text[size]) ++size;
    return size;
}

int strncmp(const char* left, const char* right, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        unsigned char a = (unsigned char) left[i];
        unsigned char b = (unsigned char) right[i];
        if (a != b || !a) return (int) a - (int) b;
    }
    return 0;
}

char* strncpy(char* destination, const char* source, size_t count) {
    size_t i = 0;
    for (; i < count && source[i]; ++i) destination[i] = source[i];
    for (; i < count; ++i) destination[i] = 0;
    return destination;
}

static void* allocate(size_t size, bool clear) {
    if (size > SIZE_MAX - sizeof(struct allocation_header) - 15U) return NULL;
    size_t aligned = (size + sizeof(struct allocation_header) + 15U) & ~(size_t) 15U;
    if (aligned > ARENA_BYTES - arena_used) return NULL;
    struct allocation_header* header = (struct allocation_header*) &arena[arena_used];
    arena_used += aligned;
    header->size = size;
    header->magic = ALLOC_MAGIC;
    void* result = header + 1;
    if (clear) memset(result, 0, size);
    return result;
}

void* malloc(size_t size) { return allocate(size, false); }
void* calloc(size_t count, size_t size) {
    if (size && count > SIZE_MAX / size) return NULL;
    return allocate(count * size, true);
}
void free(void* pointer) { (void) pointer; }
void* realloc(void* pointer, size_t size) {
    if (!pointer) return malloc(size);
    if (!size) return NULL;
    struct allocation_header* old = (struct allocation_header*) pointer - 1;
    if (old->magic != ALLOC_MAGIC) return NULL;
    void* result = malloc(size);
    if (result) memcpy(result, pointer, old->size < size ? old->size : size);
    return result;
}

void* anonymousMemoryMap(size_t size) { return calloc(1, size); }
void mappedMemoryFree(void* memory, size_t size) { (void) memory; (void) size; }

int __clzdi2(unsigned long long value) {
    if (!value) return 64;
    int bits = 0;
    for (unsigned long long mask = 1ULL << 63; !(value & mask); mask >>= 1) ++bits;
    return bits;
}

/* 忽略上游调试日志。用户看见的提示由 mgba_user.c 直接调用 write 发送。 */
int printf(const char* format, ...) { (void) format; return 0; }
int vprintf(const char* format, va_list args) { (void) format; (void) args; return 0; }

/* 从 2026 年 1 月 1 日零时（UTC）开始，每帧 280896 个周期，每秒 16777216 个周期。
 * 重启这个用户程序，卡带时钟就从头走。 */
extern uint64_t oslab_mgba_elapsed_frames;
long time(long* result) {
    long value = 1767225600L + (long) (oslab_mgba_elapsed_frames * 280896U / 16777216U);
    if (result) *result = value;
    return value;
}

static int leap_year(int year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

struct tm* localtime_r(const long* value, struct tm* result) {
    if (!result || !value || *value < 0) return NULL;
    long days = *value / 86400;
    long seconds = *value % 86400;
    *result = (struct tm) { .tm_sec = seconds % 60, .tm_min = seconds / 60 % 60,
        .tm_hour = seconds / 3600, .tm_wday = (days + 4) % 7 };
    int year = 1970;
    while (days >= 365 + leap_year(year)) days -= 365 + leap_year(year++);
    result->tm_year = year - 1900;
    result->tm_yday = days;
    static const int month_days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int month = 0;
    for (;;) {
        int count = month_days[month] + (month == 1 && leap_year(year));
        if (days < count) break;
        days -= count;
        ++month;
    }
    result->tm_mon = month;
    result->tm_mday = days + 1;
    return result;
}

/* 模拟 BIOS 做仿射变换时需要正弦和余弦。这里用多项式近似，
 * 由软浮点库完成运算，省去宿主的 libm。 */
float sinf(float input) {
    const double pi = 3.14159265358979323846;
    double x = input;
    while (x > pi) x -= 2 * pi;
    while (x < -pi) x += 2 * pi;
    double square = x * x;
    double term = x;
    double sum = x;
    for (unsigned n = 1; n <= 9; ++n) {
        term *= -square / ((2 * n) * (2 * n + 1));
        sum += term;
    }
    return (float) sum;
}

float cosf(float input) {
    return sinf(input + 1.57079632679489661923f);
}

int abs(int value) {
    return value < 0 ? -value : value;
}

div_t div(int numerator, int denominator) {
    div_t result = { numerator / denominator, numerator % denominator };
    return result;
}

/* MidiKey2Freq 要算 2 的实数次幂。把指数拆成整数和小数 f，
 * 用 exp(f * ln(2)) 的前几项估计小数部分，再按整数部分乘除 2。 */
float exp2f(float input) {
    if (input > 31.f) return 2147483648.f;
    if (input < -32.f) return 0.f;
    int exponent = (int) input;
    if ((float) exponent > input) --exponent;
    float x = (input - (float) exponent) * 0.6931471805599453f;
    float term = 1.f;
    float result = 1.f;
    for (int n = 1; n <= 10; ++n) {
        term *= x / (float) n;
        result += term;
    }
    if (exponent >= 0) {
        while (exponent--) result *= 2.f;
    } else {
        while (exponent++) result *= 0.5f;
    }
    return result;
}

/* 课程内核没有用户信号。同步异常终止本任务，shell 仍能收到完成通知。 */
_Noreturn void abort(void) {
    static const char message[] = "mgba: aborted\n";
    (void) oslab_sys_write(2, message, sizeof message - 1);
    __builtin_trap();
}

_Noreturn void __oslab_mgba_assert_fail(const char* expression, const char* file, unsigned line) {
    (void) expression;
    (void) file;
    (void) line;
    abort();
}
