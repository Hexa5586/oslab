/** @file
 * @brief 只接入实验七的测量副本。单核运行，任务不会在计时函数中途被调走。
 */
#ifndef STUDY_H
#define STUDY_H
#include "kernel.h"

/** @brief 当前一片的时钟拍数。测量之外仍用参考内核的 1 毫秒。 */
extern uint64_t slice_ticks;

/** @brief 在预热之后运行四档时间片，打印每轮原始数据并恢复原有时长。 */
void study_run(void);

/** @brief 创建时第一次排入就绪队列，按先后记作 A、B。
 * @param id 新任务的正整数编号。随后因抢占而重新入队时不调用。
 */
void study_ready(uint64_t id);

/** @brief 调度器选好下一个任务时记一次，连续选中同一任务也保留。
 * @param id 已写入 RUNNING 状态的任务号。
 */
void study_pick(uint64_t id);

/** @brief 记录完成时刻，先后次序不受 join 顺序影响。
 * @param id 刚写入 EXITED 状态的任务号。
 */
void study_exit(uint64_t id);

/** @brief 测量期间先将用户输出存入内存，其他时候直接交给串口。
 * @param data 已从用户空间复制出来的有效字节。
 * @param size 本批字节数，受 write_output 的 128 字节缓冲区限制。
 */
void study_write(const uint8_t *data, size_t size);
#endif
