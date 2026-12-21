/** @file
 * @brief 用户程序的退出结果和实验三的测试入口。地址空间接口见 memory.h。
 */
#ifndef OSLAB_USER_ENTRY_H
#define OSLAB_USER_ENTRY_H
#include <stdint.h>
#define OSLAB_USER_READ UINT64_C(1)
#define OSLAB_USER_WRITE UINT64_C(2)
#define OSLAB_USER_EXECUTE UINT64_C(4)
#define OSLAB_USER_ACCESS UINT64_C(8)
/** 退出或异常时由 oslab_space_execute 写入，一共 16 字节。 */
struct oslab_user_result {
    int64_t status;  /**< exit 的参数（0 到 INT32_MAX），或同步错误的负 errno。 */
    uint64_t reason; /**< 1 表示 exit，2 表示同步错误。 */
};
_Static_assert(sizeof(struct oslab_user_result) == 16, "oslab_user_result ABI");
void oslab_judge_lab_3_testcase(void);
void oslab_judge_lab_3_group_trap_testcase(void);
void oslab_judge_lab_3_case_trap_registers_testcase(void);
void oslab_judge_lab_3_case_trap_sepc_testcase(void);
void oslab_judge_lab_3_case_trap_scause_testcase(void);
void oslab_judge_lab_3_case_trap_bad_syscall_testcase(void);
void oslab_judge_lab_3_case_trap_continuous_testcase(void);
void oslab_judge_lab_3_case_trap_s_timer_testcase(void);
#endif
