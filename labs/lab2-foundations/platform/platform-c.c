/* 读取C工程自己的给定平台声明；不复制头文件中的数值。 */
#include <oslab/platform.h>
#include "platform-practice.h"
void oslab_platform_practice_c_snapshot(struct oslab_platform_snapshot *out) {
    *out = (struct oslab_platform_snapshot){
        {OSLAB_RAM_BASE, OSLAB_RAM_SIZE, OSLAB_RAM_END, OSLAB_UART0_BASE,
         OSLAB_UART0_SIZE, OSLAB_UART0_INPUT_CLOCK_HZ, OSLAB_UART0_INTERRUPT,
         OSLAB_RTC_BASE, OSLAB_RTC_SIZE, OSLAB_TIMEBASE_FREQUENCY_HZ},
        {OSLAB_RTC_BASE_TIME, OSLAB_RTC_CLOCK, OSLAB_RTC_DRIFTFIX}
    };
}
