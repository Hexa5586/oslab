// SPDX-License-Identifier: MIT
/** @file
 * @brief 把分批到达的串口字节拼成一行。每次处理到行尾或暂时没有字节可读就返回。
 */
#include <stddef.h>
#include <stdint.h>
#include <oslab/framework.h>

static bool reader_is_valid(const struct oslab_line_reader *reader) {
    return reader != NULL && reader->buffer != NULL && reader->capacity != 0U
        && reader->length < reader->capacity;
}

/* 上次返回 READY 或 OVERFLOW 后，调用者要先读走这一行。
 * 到下一次 poll 才能清空。skip_lf 留下来，因为 LF 可能还没到。 */
static void begin_next_line(struct oslab_line_reader *reader) {
    reader->length = 0U;
    reader->discarding = false;
    reader->ready = false;
    reader->buffer[0] = '\0';
}

enum oslab_line_result oslab_line_reader_init(
    struct oslab_line_reader *reader,
    char *buffer,
    size_t capacity
) {
    if (reader == NULL || buffer == NULL || capacity == 0U) {
        return OSLAB_LINE_BAD_ARGUMENT;
    }
    reader->buffer = buffer;
    reader->capacity = capacity;
    reader->length = 0U;
    reader->discarding = false;
    reader->ready = false;
    reader->skip_lf = false;
    buffer[0] = '\0';
    return OSLAB_LINE_PENDING;
}

enum oslab_line_result oslab_line_reader_poll(
    struct oslab_line_reader *reader,
    size_t *out_length
) {
    if (!reader_is_valid(reader) || out_length == NULL) {
        return OSLAB_LINE_BAD_ARGUMENT;
    }
    if (reader->ready) {
        begin_next_line(reader);
    }

    for (;;) {
        int32_t input = oslab_uart_try_get();
        /* 先区分 -1 和 255，再缩成单字节。0 也是一个输入字节。 */
        if (input == -1) {
            *out_length = reader->length;
            return OSLAB_LINE_PENDING;
        }
        uint8_t byte = (uint8_t)input;

        /* "a\r\nb" 只交出一行 a。若收到的是 "a\rb"，b 仍是下一行的首字节。 */
        if (reader->skip_lf) {
            reader->skip_lf = false;
            if (byte == (uint8_t)'\n') {
                continue;
            }
        }
        if (byte == (uint8_t)'\r' || byte == (uint8_t)'\n') {
            enum oslab_line_result result = reader->discarding
                ? OSLAB_LINE_OVERFLOW
                : OSLAB_LINE_READY;
            if (byte == (uint8_t)'\r') {
                reader->skip_lf = true;
            }
            reader->discarding = false;
            reader->ready = true;
            *out_length = reader->length;
            return result;
        }

        /* 长行的后半截不能变成一条新命令。溢出后连退格键也一并丢弃。 */
        if (reader->discarding) {
            continue;
        }

        /* 让调用者知道这里读到了 NUL，缓冲区仍是此前那段字符串。 */
        if (byte == 0U) {
            *out_length = reader->length;
            return OSLAB_LINE_NUL;
        }

        /* BS 和 DEL 都撤销一个字节。一个汉字可能占多个字节。 */
        if (byte == 0x08U || byte == 0x7fU) {
            if (reader->length != 0U) {
                --reader->length;
                reader->buffer[reader->length] = '\0';
            }
            continue;
        }

        /* 最后一个位置留给字符串结尾的 NUL。 */
        if (reader->length >= reader->capacity - 1U) {
            reader->discarding = true;
            continue;
        }
        reader->buffer[reader->length] = (char)byte;
        ++reader->length;
        reader->buffer[reader->length] = '\0';
    }
}
