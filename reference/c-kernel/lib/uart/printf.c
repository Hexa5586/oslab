// SPDX-License-Identifier: MIT
/** @file
 * @brief 简化的内核 printf。支持的格式见 framework.h，输出由 oslab_uart_put() 完成。
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <oslab/framework.h>

/** @brief 即使在 RV64 上，printf 的 int 返回值也只有 32 位。 */
enum {
    OSLAB_PRINTF_INT_MAX = 0x7fffffff /**< 单次调用可报告的最大发送字节数。 */
};

_Static_assert(sizeof(int) == 4U, "OSLab printf requires a 32-bit int");
_Static_assert(sizeof(unsigned int) == 4U, "OSLab printf requires a 32-bit unsigned int");

/**
 * @brief 向串口提交一个字节并更新本次输出总长度。
 * @param byte 原样发送的字节，0 也计入输出。
 * @param count 指向本次调用已发送字节数的计数器。
 * @return 提交后加一并返回真。计数已达上限时不再发送，返回假。
 */
static bool emit_byte(uint8_t byte, int *count) {
    /* 必须在写设备前检查，否则即使报告失败，也已多送出一个无法计数的字节。 */
    if (*count == OSLAB_PRINTF_INT_MAX) {
        return false;
    }
    oslab_uart_put(byte);
    ++*count;
    return true;
}

/**
 * @brief 逐字节发送 C 字符串，省略末尾的零。
 * @param text 调用期间可读的字符串，空指针按字面文本 (null) 处理。
 * @param count 指向累计字节数，已发送的前缀也计入。
 * @return 读到字符串结尾返回真，计数达到上限且仍有字节待发时返回假。
 */
static bool emit_string(const char *text, int *count) {
    const char *cursor = text == NULL ? "(null)" : text;
    /* 按字节遍历。转为 unsigned char 后再取八位，保留非 ASCII 字节的位模式。 */
    while (*cursor != '\0') {
        if (!emit_byte((uint8_t)(unsigned char)*cursor, count)) {
            return false;
        }
        ++cursor;
    }
    return true;
}

/**
 * @brief 把 32 位无符号整数转换成数字字符后发送，不加前缀。
 * @param value 要转换的数，0 也会输出一个数字。
 * @param base 调用者传 10 或 16，十六进制使用小写字母。
 * @param count 指向本次调用累计发送的字节数。
 * @return 所有数字发出返回真，计数不足以容纳余下字符返回假，已发前缀保留。
 */
static bool emit_unsigned(unsigned int value, unsigned int base, int *count) {
    /** @brief 余数 0 到 15 对应的字符表，两种进制共享，程序运行期间只读。 */
    static const char digits[] = "0123456789abcdef";
    /* 按每个二进制位都占一个字符留足空间。用 used 记录长度，不需要补 NUL。 */
    char reversed[sizeof(value) * 8U];
    size_t used = 0;
    /* 余数先给出个位，暂存后倒着输出。值为 0 时也要取出一个 0。 */
    do {
        reversed[used] = digits[value % base];
        ++used;
        value /= base;
    } while (value != 0U);
    /* 先减再读，从最高有效位开始发送，直到下标 0。 */
    while (used != 0U) {
        --used;
        if (!emit_byte((uint8_t)(unsigned char)reversed[used], count)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief 以十进制输出 32 位有符号数，只有负数带符号。
 * @param value 待输出的整数，包括 INT_MIN。
 * @param count 指向累计字节数，负号单独计一个字节。
 * @return 全部发出返回真，计数不足返回假，已发出的负号或数字不会撤回。
 */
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

/**
 * @brief 解释简化格式串，逐字节发送到串口。不会自动换行或等待线路排空。
 * @param format 以 NUL 结束的可读格式串，支持 %%、%c、%s、%d、%u 和 %x。
 * @param ... 依次匹配占位符。%c 和 %d 取 int，%s 取字符串指针，%u 和 %x 取 unsigned int。
 * 可变参数不携带类型信息，调用者须保证数量和类型正确。%% 不消耗实参。
 * @return 成功返回提交的字节数。格式串指针为空、格式有误或计数溢出返回 -1，已发送内容保留。
 */
int oslab_printf(const char *format, ...) {
    va_list arguments;
    int count = 0;
    if (format == NULL) {
        return -1;
    }
    /* 从最后一个具名参数之后开始取值。此后每条返回路径都要用 va_end 结束遍历。 */
    va_start(arguments, format);
    while (*format != '\0') {
        char conversion;
        /* 普通字节不消耗实参，按原样发送，随后继续扫描。 */
        if (*format != '%') {
            if (!emit_byte((uint8_t)(unsigned char)*format, &count)) {
                va_end(arguments);
                return -1;
            }
            ++format;
            continue;
        }
        ++format;
        /* 百分号后必须还有一个转换字符。单独出现在末尾的百分号属于格式错误。 */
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
            /* 不猜测未知格式所占的参数大小，直接停止，避免后续取错参数。 */
            default:
                va_end(arguments);
                return -1;
        }
    }
    va_end(arguments);
    return count;
}
