/* 实验二已提供组件练习；八项组件练习均返回，普通关机体验由学生在运行结束时自行安排。 */
#ifndef OSLAB_LAB2_PRACTICE_H
#define OSLAB_LAB2_PRACTICE_H
#include <stdint.h>
typedef uint64_t (*oslab_linking_callback_t)(uint64_t);
/**
 * @brief 把输入值加 5。
 * @param[in] x 任意 64 位无符号整数。
 * @return 返回 `x + 5` 的低 64 位。例如传入 `UINT64_MAX`，结果是 4。
 */
uint64_t oslab_linking_external_add(uint64_t x);
/**
 * @brief 同步调用一次回调，返回后不保存函数指针。
 * @param[in] x 任意 64 位无符号整数。先加 1，再把结果传给 `f`。
 * @param[in] f 非空函数指针，接收并返回一个 64 位无符号整数。
 * @return 返回 `f(x + 1) + 2`，两次加法都只保留低 64 位。
 */
uint64_t oslab_linking_external_callback(uint64_t x, oslab_linking_callback_t f);
void oslab_judge_lab_2_testcase(void);
void oslab_judge_lab_2_group_practice_testcase(void);
void oslab_judge_lab_2_case_interfaces_direct_testcase(void);
void oslab_judge_lab_2_case_interfaces_callback_testcase(void);
void oslab_judge_lab_2_case_interfaces_resource_boundaries_testcase(void);
void oslab_judge_lab_2_case_heap_allocate_read_testcase(void);
void oslab_judge_lab_2_case_heap_invalid_preserve_testcase(void);
void oslab_judge_lab_2_case_heap_exhaust_preserve_testcase(void);
void oslab_judge_lab_2_case_heap_release_reuse_testcase(void);
void oslab_judge_lab_2_case_heap_restore_sie_testcase(void);
#endif
