/** @file
 * @brief write 用一小块内核数组中转。read 可能要等时钟中断看到新字节，再回到原来的栈。
 */
#include "services.h"

/** @brief 当前获准读取串口的任务号。开机时为 0，表示暂时没有前台读者。 */
static uint64_t stdin_owner;
/** @brief 标准输入归属的代次，每次真正易主才递增一次。阻塞的读者据此判断旧请求是否失效。 */
static uint64_t stdin_generation;
static int32_t input_byte = -1; /**< 时钟轮询和 read 共用的一个暂存字节。-1 表示空，0 到 255 都是有效输入。 */

/**
 * @brief 改变输入归属并唤醒旧读者，让它有机会结束原来的 read。未换人时保持原状。
 * @param id 已核实的新前台任务号，传 0 清空归属。
 */
static void change_stdin_owner(uint64_t id) {
    uint64_t previous = stdin_owner;
    if (previous == id)
        return;
    stdin_owner = id;
    /* 归属从 A 转给 B 再转回 A，任务号看起来相同，代次却已不同，A 的旧请求仍会失败。 */
    stdin_generation++;
    if (previous)
        task_wake_input(previous);
}

/**
 * @brief 由内核指定标准输入的读者。成功换人会唤醒等输入的旧读者。
 * @param id 存活任务号，传 0 撤销指定。
 * @return 成功返回 0，任务不存在或已经退出返回 -ENOENT，原归属不变。
 */
int32_t oslab_task_set_stdin_owner(uint64_t id) {
    /* 只在检查通过后改变归属。0 用来清空记录，不需要查任务表。 */
    if (id && !task_live(id))
        return -OSLAB_ENOENT;
    change_stdin_owner(id);
    return 0;
}

/**
 * @brief 退出时撤销该任务的前台资格，清理它的队列和等待登记。
 * @param id 已标记退出的任务号。
 * @param status 任务表保留的退出状态，这里的清理工作不依赖它。
 * @param reason 终止原因，无论主动退出还是异常终止都执行相同清理。
 */
void services_task_exit(uint64_t id, int32_t status, uint32_t reason) {
    /* 这里只关心退出者的身份。状态和原因留给等待任务结束的调用者读取。 */
    (void)status;
    (void)reason;
    if (stdin_owner == id)
        change_stdin_owner(0);
    mq_task_exit(id);
}

/**
 * @brief 在时钟中断中替等待读取的任务暂存一个字节。真正写入用户页要等读者恢复执行。
 * @return 有等待者且已有字节、已请求唤醒时返回 true，没有等待者或没有字节时返回 false。
 */
bool services_poll_stdin(void) {
    /* 无人等待读取时不碰串口。上次暂存的字节还没取走时，也不能用下个字节覆盖它。 */
    if (!task_has_input_waiters())
        return false;
    if (input_byte < 0)
        input_byte = oslab_uart_try_get();
    if (input_byte < 0)
        return false;
    task_wake_input(stdin_owner);
    return true;
}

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

/**
 * @brief 前台读者取到一个字节就返回，暂时没有输入则阻塞，不必等到缓冲区填满。
 * @param fd 标准输入的描述符，只接受 0。
 * @param address 用户缓冲区的首地址，非空请求需要整个区间可写。
 * @param count 缓冲区容量，单位为字节。0 仍检查身份，但不访问地址或串口。
 * @return 成功返回 1 或 0。没有当前任务返回 -EPERM，描述符错误或失去前台返回 -EBADF，地址错误沿用验证结果。
 */
int64_t read_input(uint64_t fd, uint64_t address, size_t count) {
    if (fd != 0)
        return -OSLAB_EBADF;
    uint64_t id = task_current_id();
    if (!id)
        return -OSLAB_EPERM;
    if (stdin_owner != id)
        return -OSLAB_EBADF;
    if (!count)
        return 0;

    /* 在第一次可能阻塞前记住代次。每次醒来先判断归属有无变化，再重新检查用户页。 */
    uint64_t generation = stdin_generation;
    for (;;) {
        /* 先查整个目的区，哪怕只有最后一页不可写也不能取走按键。 */
        int rc = user_validate(task_current_space(), address, count, true);
        if (rc)
            return rc;
        /* 中断可能已经取到一个字节，优先消费它。没有暂存数据才直接尝试读串口。 */
        if (input_byte < 0)
            input_byte = oslab_uart_try_get();
        if (input_byte >= 0) {
            uint8_t byte = (uint8_t)input_byte;
            if (user_copy_out(task_current_space(), address, &byte, 1))
                kernel_fail("刚检查过的输入地址应当可写");
            /* 确认已经交给用户以后才腾空暂存位置，字节 0 也能在这里正常返回。 */
            input_byte = -1;
            return 1;
        }
        /* 中断仍关着。从查看串口到登记等待之间，时钟不会抢先把字节取走。 */
        task_block_input();
        if (generation != stdin_generation)
            return -OSLAB_EBADF;
    }
}
