/* 真正的read/write/exit用户ABI输入。普通课程驱动会把第一data页改成RO，
 * 第二页换成非相邻backing；用户结果放在第二页，不越权写RO测试输入。
 * 输入一次提供PQ：先合法读取P完成握手，最后合法读取Q证明非法read未消费它。 */
#include "oslab/syscall.h"
/* 非空只读段同时保留ELF输入用途标识。 */
__attribute__((used)) static const char purpose[] = "SV39-ABI";
#include <stdint.h>
__attribute__((aligned(4096),
               used)) volatile uint8_t memory_probe_data[8192] = {
    [0] = 0x41,   [4094] = 'A', [4095] = 'B',
    [4096] = 'C', [4097] = 'D', [4112] = 0x55};
int oslab_memory_probe_main(uint64_t argc, const char *const *argv) {
  (void)argc;
  (void)argv;
  volatile int64_t *result = (volatile int64_t *)(uintptr_t)0x21020;
  result[0] = 0x53563339;
  result[1] = oslab_sys_read(0, (void *)(uintptr_t)0x21011, 1);
  result[2] = *(volatile uint8_t *)(uintptr_t)0x21011;
  result[3] = oslab_sys_write(1, (const void *)(uintptr_t)0x20ffe, 4);
  result[4] = oslab_sys_write(1, (const void *)(uintptr_t)0x40ffe, 4);
  result[5] = oslab_sys_read(0, (void *)(uintptr_t)0x20000, 4);
  result[6] = oslab_sys_write(1, (const void *)(uintptr_t)(UINT64_MAX - 1), 4);
  result[7] = oslab_sys_write(1, (const void *)(uintptr_t)0x30000, 1);
  result[8] = *(volatile uint8_t *)(uintptr_t)0x21010;
  result[9] = oslab_sys_read(0, (void *)(uintptr_t)0x21010, 1);
  result[10] = *(volatile uint8_t *)(uintptr_t)0x21010;
  result[11] = 1;
  return 0;
}
