/* Actual static U program: observe initialized data and every BSS byte. */
#include <stdint.h>
#include <stddef.h>
#include "oslab/syscall.h"
static volatile uint64_t initial_data=UINT64_C(0x4f534c4142434445);
static volatile uint8_t zeroed[4097];
static const char message[]="elf-c: write reached\n";
int main(int argc, const char *const *argv) {
    (void)argc; (void)argv;
    if(initial_data!=UINT64_C(0x4f534c4142434445)) return 11;
    for(size_t i=0;i<sizeof zeroed;i++) if(zeroed[i]!=0) return 12;
    zeroed[0]=(uint8_t)initial_data; zeroed[4096]=zeroed[0];
    return oslab_sys_write(1,message,sizeof message-1)==sizeof message-1 ? 0:13;
}
