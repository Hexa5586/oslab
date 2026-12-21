/** @file
 * @brief 内核里的地址、寄存器和陷阱帧。汇编按相同的字节偏移读写这份现场。
 */

#ifndef REFERENCE_KERNEL_H
/** @brief 同一编译单元只需一份内核公共声明和内联函数定义。 */
#define REFERENCE_KERNEL_H

#include <oslab/framework.h>
#include <oslab/memory.h>
#include <oslab/core-services.h>
#include <oslab/graphics.h>
#include <oslab/judge.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/** @brief Sv39 最小页的字节数。页内偏移占低 12 位。 */
#define PAGE_BYTES UINT64_C(4096)

/** @brief 物理地址加这个字节偏移得到内核高半区别名。访问前仍须确认该页已映射。 */
#define KERNEL_OFFSET UINT64_C(0xffffffbf80000000)

/** @brief 用户虚拟地址区间的起点。低 64 KiB 留空，便于发现空指针附近的访问。 */
#define USER_LOW UINT64_C(0x10000)
/** @brief 用户地址范围的上界，不含这一地址。空栈的 sp 可以取这个值，取指或访存不能从这里开始。 */
#define USER_HIGH UINT64_C(0x3fffff0000)
/** @brief 用户栈最低一页的起始地址。向上共 16 页，即 64 KiB。 */
#define USER_STACK_LOW UINT64_C(0x3ffffe0000)
/** @brief 向低地址生长的栈的上界。压入数据时先减少 sp。 */
#define USER_STACK_TOP UINT64_C(0x3fffff0000)
/** @brief 紧挨栈底的保护页起点。此页留空，栈越过下界访问这里时会出错。 */
#define USER_GUARD UINT64_C(0x3ffffdf000)

/** @brief trap.S 在内核栈上留出 304 字节。系统调用的 a0、a7 分别在偏移 80、136。 */
struct trap_frame {
    uint64_t x[32], /**< x[n] 在偏移 8n。x2 保存被打断的 sp，x5 保存 t0。 */
        sstatus,    /**< +256。第 8 位 SPP 为 1 表示来自 S 态，为 0 表示来自 U 态。 */
        sepc,       /**< +264。sret 恢复的指令地址，时钟中断返回时保持原值。 */
        scause,     /**< +272。最高位为 1 表示中断，为 0 表示同步异常。其余位是原因码。 */
        stval,      /**< +280。例如，缺页时可在这里找到出错地址。 */
        kernel_sp;  /**< +288。返回 U 态前写入 sscratch 的内核栈顶。返回 S 态时为零。 */
} __attribute__((aligned(16)));

/* 和 trap.S 中的 sd、ld 对照。只看总大小，发现不了两个字段写反了。 */
_Static_assert(offsetof(struct trap_frame, sstatus) == 256, "sstatus 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, sepc) == 264, "sepc 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, scause) == 272, "scause 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, stval) == 280, "stval 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, kernel_sp) == 288, "kernel_sp 的偏移须与汇编一致");
_Static_assert(sizeof(struct trap_frame) == 304, "陷阱帧须与汇编一致");

/**
 * @brief 读取本 hart 可见的 time 计数器，本机每毫秒走 10000 拍。
 * @return 采样时的 64 位绝对拍数，每拍 100 纳秒。
 */
static inline uint64_t ticks_now(void) {
    uint64_t n;
    /* rdtime 读取的是持续运行的硬件计数器，即使还没打开时钟中断也会增加。 */
    __asm__ volatile("rdtime %0" : "=r"(n));
    return n;
}

/**
 * @brief 读取当前地址翻译模式、地址空间标识和根页表位置。
 * @return 完整的 satp 值。Sv39 下低 44 位是物理页号，左移 12 位才是根表字节地址。
 */
static inline uint64_t satp_read(void) {
    uint64_t n;
    /* 只复制寄存器的值，保留当前页表和已有的地址翻译缓存。 */
    __asm__ volatile("csrr %0, satp" : "=r"(n));
    return n;
}

/** @brief 关闭当前 hart 的 S 态中断，保留 sstatus 中的其他位。 */
static inline void irq_off(void) {
    /* 立即数 2 只选中第 1 位 SIE，sie 寄存器里各中断源的使能位仍保留。 */
    __asm__ volatile("csrci sstatus, 2" ::: "memory");
}

/** @brief 本机只有一个 hart。让先前对页表的修改对后续地址翻译生效，包括改过的上级表。 */
static inline void tlb_all(void) {
    /* 省略两个操作数相当于都给 x0，覆盖所有虚拟地址和地址空间标识。 */
    __asm__ volatile("sfence.vma" ::: "memory");
}

/** @brief 把程序装进内存后，在本 hart 第一次从这些地址取指前同步。 */
static inline void instruction_fence(void) {
    /* 刚写入的指令可能还没有出现在取指路径上，切到新程序前在本 hart 同步一次。 */
    __asm__ volatile("fence.i" ::: "memory");
}

/**
 * @brief 把内核无法继续运行的原因写到串口并关机，调用后不会返回。
 * @param message 以零结尾的内核字符串，在输出完成前须保持可读。
 */
_Noreturn void kernel_fail(const char *message);

/** @brief 关中断，等串口发完最后一位，再请求固件关机。固件若返回就留在等待循环。 */
_Noreturn void kernel_shutdown(void);

/**
 * @brief 按长度输出一段内核数据，允许其中包含零字节。
 * @param bytes 可供内核读取的缓冲区。
 * @param length 要发送的字节数。
 */
void uart_write(const void *bytes, size_t length);

/** @brief 把汇编入口写入 stvec，并清空 sscratch 表示当前使用内核栈。进入 U 态前才写入栈顶。 */
void trap_install(void);

/**
 * @brief 按原始陷阱帧输出特权级、原因、指令地址和附加信息，保留现场供后续处理。
 * @param frame 尚未改作返回现场的只读陷阱帧。
 */
void trap_report(const struct trap_frame *frame);

/** @brief 先关 S 态全局中断并约定首个期限，再设 sie.STIE。进入 U 态后时钟就能抢占。 */
void timer_start(void);

/**
 * @brief 在启动页表上为八个 Virtio 设备窗口建立内核映射。
 * @return 成功或已初始化返回 0，目标根表项已被占用返回 -5。
 */
int devices_init(void);

/**
 * @brief 从 Virtio 输入设备中选出支持 KEY_A 的键盘，启动接收队列。
 * @return 就绪返回 0，找不到键盘返回 -OSLAB_ENODEV，启动失败返回 -OSLAB_EIO。
 */
int input_init(void);

/** @brief 键盘初始化后轮询一次，把已完成的按键事件暂存在内核。这里不访问用户内存。 */
void graphics_poll(void);

/**
 * @brief 按 a7 处理显示帧提交或读取按键两种调用。
 * @param frame 当前任务的陷阱帧，a0 起的寄存器描述用户缓冲区。
 * @return 提交成功返回 0，读取成功返回记录数，失败返回负错误码。
 */
int64_t graphics_syscall(struct trap_frame *frame);

/**
 * @brief 交还前台并投递已预约的完成记录，最后清理退出者的队列。
 * @param id 已标记退出、尚未回收的任务号。
 * @param status 供通知使用的退出状态。因异常结束时通知中改填 -1。
 * @param reason 1 表示正常退出，2 表示任务异常。
 */
void services_task_exit(uint64_t id, int32_t status, uint32_t reason);

/**
 * @brief 有读者阻塞时为它暂存一个串口字节，数据留给 read 复制。
 * @return 有字节且已请求唤醒读者时为真。无人等待或没有数据时为假。
 */
bool services_poll_stdin(void);

/**
 * @brief 取消完成通知时，若孩子还持有前台且父任务仍活着，就归还标准输入。
 * @param owner 预约这条通知的父任务号。
 * @param child 原定要报告退出结果的子任务号。
 */
void services_completion_cancelled(uint64_t owner, uint64_t child);

/** @brief 挂载课程文件系统，启动 shell 并交给它标准输入。回收 shell 后关机，启动失败时报告并停机。 */
_Noreturn void services_run_shell(void);

#endif
