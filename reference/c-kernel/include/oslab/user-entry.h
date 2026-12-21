/** @file
 * @brief 用户程序退出或发生异常时，内核要交还什么。
 */
#ifndef OSLAB_USER_ENTRY_H
#define OSLAB_USER_ENTRY_H

#include <stdint.h>
#include "judge.h"

/** @brief 允许读取。接口用第 0 位，换成 Sv39 叶项时要移到第 1 位。 */
#define OSLAB_USER_READ    UINT64_C(1)
/** @brief 允许写入。Sv39 的可写页也要可读，单独请求写权限没有合法的叶项编码。 */
#define OSLAB_USER_WRITE   UINT64_C(2)
/** @brief 允许从映射中取指。装入程序后，入口必须落在允许执行的用户页上。 */
#define OSLAB_USER_EXECUTE UINT64_C(4)
/** @brief 允许用户态访问。它不自动授予读、写或取指权限，仍要检查相应的位。 */
#define OSLAB_USER_ACCESS  UINT64_C(8)

/** oslab_space_execute() 成功进入用户态后，由这两个字段报告结果。 */
struct oslab_user_result {
    int64_t status;  /**< exit 的完整参数（0 到 INT32_MAX），或同步错误的负错误码。 */
    uint64_t reason; /**< 1 表示退出，2 表示同步异常。 */
};
_Static_assert(sizeof(struct oslab_user_result) == 16, "oslab_user_result ABI");

#endif
