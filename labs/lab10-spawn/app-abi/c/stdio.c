#include "../../common/result.h"
#include "oslab/app.h"
#include <stdint.h>
extern void app_abi_anchor(void);
/* 只通过学生read/write取得并回显真实UART字节；S驱动窗口会检查全部输出。 */
int main(int argc, char **argv) {
  app_abi_anchor();
  app_begin();
  app_fact(argc);
  app_fact(argv && argv[0] && !argv[1]);
  uint8_t byte = 0;
  app_fact(oslab_sys_read(3, &byte, 1));
  app_fact(oslab_sys_read(0, &byte, 1));
  app_fact(byte);
  app_fact(oslab_sys_write(1, &byte, 1));
  app_complete();
  return 0;
}
