/** @file
 * @brief 程序说要写 count 个字节。用户缓冲区可以很大，内核中转用的数组只要 128 字节。
 */
#include "services.h"

/**
 * @brief 把用户缓冲区的全部字节发到串口。先核对整段可读，避免第二页错误时第一页已经发出。
 * @param fd 标准输出为 1，标准错误为 2，两者都使用同一串口。
 * @param address 当前任务的源缓冲区首地址。
 * @param count 请求写出的字节数，0 表示不访问源地址。
 * @return 成功返回 count。描述符不合要求返回 -EBADF，地址回绕或不可读返回相应负错误码。
 */
int64_t write_output(uint64_t fd, uint64_t address, size_t count) {
    if (fd != 1 && fd != 2)
        return -OSLAB_EBADF;
    Space *space = task_current_space();
    int rc = user_validate(space, address, count, false);
    if (rc)
        return rc;
    /* 用定长内核数组分批中转，用户提供的长度再大也只占用 128 字节的中转空间。 */
    uint8_t bytes[128];
    for (size_t done = 0; done < count;) {
        /* 最后一批可能不足 128 字节，只复制和发送尚未处理的部分。 */
        size_t n = count - done;
        if (n > sizeof(bytes))
            n = sizeof(bytes);
        /* 验证和复制之间没有切换任务，已经验证过的映射若消失，说明内核状态出错。 */
        if (user_copy_in(space, bytes, address + done, n))
            kernel_fail("刚检查过的输出地址应当可读");
        uart_write(bytes, n);
        done += n;
    }
    return (int64_t)count;
}
