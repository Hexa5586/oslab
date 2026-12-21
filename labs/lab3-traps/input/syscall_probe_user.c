/* Original controlled write/exit fragment, using the normal public SDK. */
#include "oslab/syscall.h"
#include "oslab/syscall_contract.h"
void oslab_trap_syscall_user(void) {
  static const char message[]="trap: write reached\n";
  int64_t written=oslab_sys_write(OSLAB_CONTRACT_STDOUT_FD,message,sizeof(message)-1);
  oslab_sys_exit(written==(int64_t)(sizeof(message)-1)?0:1);
}
