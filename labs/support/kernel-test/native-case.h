#ifndef OSLAB_NATIVE_CASE_H
#define OSLAB_NATIVE_CASE_H
#include <stdint.h>
/* Native testcase diagnostic writer for existing byte-output callbacks.
 * It supplies no UART implementation or guest feature verdict. */
static inline void oslab_native_case_line(void (*put)(uint8_t),const char *id,
                                          const char *variant,const char *suffix) {
    const char *parts[]={"\n========== OSLAB TEST CASE ",id,
        variant&&*variant?"::":"",variant?variant:"",suffix," ==========\n"};
    for(unsigned i=0;i<6;++i)for(const char *p=parts[i];*p;++p)put((uint8_t)*p);
}
static inline void oslab_native_case_start(void (*put)(uint8_t),const char *id,const char *variant) {
    oslab_native_case_line(put,id,variant," START");
}
static inline void oslab_native_case_end(void (*put)(uint8_t),const char *id,const char *variant,int status) {
    oslab_native_case_line(put,id,variant,status?" END RESULT: FAIL":" END RESULT: PASS");
}
#endif
