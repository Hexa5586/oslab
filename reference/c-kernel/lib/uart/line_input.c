// SPDX-License-Identifier: MIT
/** @file
 * @brief 把分批到达的串口字节拼成一行。每次处理到行尾或暂时没有字节可读就返回。
 */
#include <stddef.h>
#include <stdint.h>
#include <oslab/framework.h>

/**
 * @brief 检查轮询所需的最小状态，仅读取，不消费输入。
 * @param reader 待检查的读取器，允许传 NULL。
 * @return 两个指针非空、容量非零且已存正文后仍有位置容纳 NUL 时为真。
 */
static bool reader_is_valid(const struct oslab_line_reader *reader) {
    /* 按短路顺序先判空。长度必须严格小于容量，才能继续写入结尾的零。 */
    return reader != NULL && reader->buffer != NULL && reader->capacity != 0U
        && reader->length < reader->capacity;
}

/**
 * @brief 在上次报告一行已结束后的首次轮询中清空正文。
 * @param reader 已初始化且上一行可读的读取器。调用者应已取走上一行。
 */
static void begin_next_line(struct oslab_line_reader *reader) {
    /* 保留 skip_lf。若上一行以 CR 结束，属于同一行尾的 LF 可能还没到。 */
    reader->length = 0U;
    reader->discarding = false;
    reader->ready = false;
    reader->buffer[0] = '\0';
}

/**
 * @brief 用调用者提供的存储准备一个空读取器，重新初始化会丢弃原来的输入状态。
 * @param reader 非空可写的读取器，后续轮询继续使用它。
 * @param buffer 在读取器使用期间持续可写的字符数组，初始化时只清零首字节。
 * @param capacity 可用字节数，包含结尾的 NUL。至少为 1，不能超过数组实际大小。
 * @return 成功返回 OSLAB_LINE_PENDING。指针为空或容量为零返回 OSLAB_LINE_BAD_ARGUMENT，保留原值。
 */
enum oslab_line_result oslab_line_reader_init(
    struct oslab_line_reader *reader,
    char *buffer,
    size_t capacity
) {
    if (reader == NULL || buffer == NULL || capacity == 0U) {
        return OSLAB_LINE_BAD_ARGUMENT;
    }
    /* 全部检查通过才绑定数组。空行只占一个结尾字节，无须清空剩余空间。 */
    reader->buffer = buffer;
    reader->capacity = capacity;
    reader->length = 0U;
    reader->discarding = false;
    reader->ready = false;
    reader->skip_lf = false;
    buffer[0] = '\0';
    return OSLAB_LINE_PENDING;
}

/**
 * @brief 消费已到达的字节，直到行尾、遇到须报告的 NUL 或暂时无数据。
 * @param reader 已初始化的读取器。收到完整行或溢出报告后，先取走正文再调用本函数。
 * @param out_length 可写的保留字节数，排除行尾和结尾 NUL。错误参数时不写。
 * @return PENDING 和 NUL 均可下次继续同一行。READY 表示整行可用，OVERFLOW 表示只保留前缀。
 * BAD_ARGUMENT 表示参数无效，未读取串口。
 */
enum oslab_line_result oslab_line_reader_poll(
    struct oslab_line_reader *reader,
    size_t *out_length
) {
    if (!reader_is_valid(reader) || out_length == NULL) {
        return OSLAB_LINE_BAD_ARGUMENT;
    }
    /* 完整行需要保留到调用者用过为止，清空动作推迟到下一次轮询。 */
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
        /* 先判断行尾，再决定是否丢弃字节。否则溢出后就再也无法退出丢弃状态。 */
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
