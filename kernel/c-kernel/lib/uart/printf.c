// SPDX-License-Identifier: MIT
/** @file
 * @brief 简化的内核 printf。支持的格式见 framework.h，输出由 oslab_uart_put() 完成。
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <oslab/framework.h>

/* 返回值是 int，即使在 RV64 上也只有 32 位。 */
enum { OSLAB_PRINTF_INT_MAX = 0x7fffffff };

_Static_assert(sizeof(int) == 4U, "OSLab printf requires a 32-bit int");
_Static_assert(sizeof(unsigned int) == 4U, "OSLab printf requires a 32-bit unsigned int");

static bool emit_byte(uint8_t byte, int *count) {
    if (*count == OSLAB_PRINTF_INT_MAX) {
        return false;
    }
    oslab_uart_put(byte);
    ++*count;
    return true;
}

static bool emit_string(const char *text, int *count) {
    const char *cursor = text == NULL ? "(null)" : text;
    while (*cursor != '\0') {
        if (!emit_byte((uint8_t)(unsigned char)*cursor, count)) {
            return false;
        }
        ++cursor;
    }
    return true;
}

static bool emit_unsigned(unsigned int value, unsigned int base, int *count) {
    static const char digits[] = "0123456789abcdef";
    char reversed[sizeof(value) * 8U];
    size_t used = 0;
    /* 余数先给出个位，暂存后倒着输出。值为 0 时也要取出一个 0。 */
    do {
        reversed[used] = digits[value % base];
        ++used;
        value /= base;
    } while (value != 0U);
    while (used != 0U) {
        --used;
        if (!emit_byte((uint8_t)(unsigned char)reversed[used], count)) {
            return false;
        }
    }
    return true;
}

static bool emit_signed(int value, int *count) {
    /* INT_MIN 的相反数超出 int 范围，先转成无符号数再做减法。 */
    unsigned int magnitude = (unsigned int)value;
    if (value < 0) {
        if (!emit_byte((uint8_t)'-', count)) {
            return false;
        }
        magnitude = 0U - magnitude;
    }
    return emit_unsigned(magnitude, 10U, count);
}

int oslab_printf(const char *format, ...) {
    va_list arguments;
    int count = 0;
    if (format == NULL) {
        return -1;
    }
    va_start(arguments, format);
    while (*format != '\0') {
        char conversion;
        if (*format != '%') {
            if (!emit_byte((uint8_t)(unsigned char)*format, &count)) {
                va_end(arguments);
                return -1;
            }
            ++format;
            continue;
        }
        ++format;
        conversion = *format;
        if (conversion == '\0') {
            va_end(arguments);
            return -1;
        }
        ++format;
        /* 可变参数里的 char 会提升成 int。取出 %c 的参数后再转回字节。 */
        switch (conversion) {
            case '%':
                if (!emit_byte((uint8_t)'%', &count)) {
                    va_end(arguments);
                    return -1;
                }
                break;
            case 'c':
                if (!emit_byte((uint8_t)va_arg(arguments, int), &count)) {
                    va_end(arguments);
                    return -1;
                }
                break;
            case 's':
                if (!emit_string(va_arg(arguments, const char *), &count)) {
                    va_end(arguments);
                    return -1;
                }
                break;
            case 'd':
                if (!emit_signed(va_arg(arguments, int), &count)) {
                    va_end(arguments);
                    return -1;
                }
                break;
            case 'u':
                if (!emit_unsigned(va_arg(arguments, unsigned int), 10U, &count)) {
                    va_end(arguments);
                    return -1;
                }
                break;
            case 'x':
                if (!emit_unsigned(va_arg(arguments, unsigned int), 16U, &count)) {
                    va_end(arguments);
                    return -1;
                }
                break;
            default:
                va_end(arguments);
                return -1;
        }
    }
    va_end(arguments);
    return count;
}
