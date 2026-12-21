/** @file
 * @brief 用户程序退出或发生异常时，内核要交还什么。
 */
#ifndef OSLAB_USER_ENTRY_H
#define OSLAB_USER_ENTRY_H

#include <stdint.h>
#include "judge.h"

/* 与 memory.h 中的四个权限位相同。填入 Sv39 页表时还要转换为硬件的位号。 */
#define OSLAB_USER_READ    UINT64_C(1)
#define OSLAB_USER_WRITE   UINT64_C(2)
#define OSLAB_USER_EXECUTE UINT64_C(4)
#define OSLAB_USER_ACCESS  UINT64_C(8)

/** oslab_space_execute() 成功进入用户态后，由这两个字段报告结果。 */
struct oslab_user_result {
    int64_t status;  /**< exit 的完整参数（0 到 INT32_MAX），或同步错误的负错误码。 */
    uint64_t reason; /**< 1 表示退出，2 表示同步异常。 */
};
_Static_assert(sizeof(struct oslab_user_result) == 16, "oslab_user_result ABI");

#endif
