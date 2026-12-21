/* 此文件单独编译成对象，链接器才将调用者与这两个定义连接起来。 */
#include "practice.h"
__attribute__((noinline)) uint64_t oslab_linking_external_add(uint64_t value)
{
    return value + UINT64_C(5);
}
__attribute__((noinline)) uint64_t oslab_linking_external_callback(
    uint64_t value, oslab_linking_callback_t callback)
{
    /* 同步调用有效回调一次，不把函数指针保存到之后使用。 */
    return callback(value + UINT64_C(1)) + UINT64_C(2);
}
