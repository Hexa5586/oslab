/* 课程用户程序自己的普通数据页。S驱动用正常map/copy接口读回；
 * 学生内核不包含此结构，也不需要写入任何测试字段。 */
#ifndef OSLAB_APP_CASE_RESULT_H
#define OSLAB_APP_CASE_RESULT_H
#include <stdint.h>
#define APP_RESULT_VA UINT64_C(0x06000000)
#define APP_RESULT_MAGIC INT64_C(0x4c414238)
struct app_case_result {
  int64_t entered, completed, count, values[64];
};
static inline volatile struct app_case_result *app_result(void) {
  return (volatile struct app_case_result *)(uintptr_t)APP_RESULT_VA;
}
static inline void app_begin(void) { app_result()->entered = APP_RESULT_MAGIC; }
static inline void app_fact(int64_t value) {
  int64_t i = app_result()->count;
  if (i >= 0 && i < 64) {
    app_result()->values[i] = value;
    app_result()->count = i + 1;
  }
}
static inline void app_complete(void) { app_result()->completed = 1; }
#endif
