/* 用公开的任务和页分配接口装入程序。测试前后各数一次空闲页。 */
#ifndef OSLAB_COURSE_ELF_H
#define OSLAB_COURSE_ELF_H
#include "../lab4-memory/sv39/memory.h"
#include <oslab/core-services.h>
#include "../support/course-resources/course-resources.h"
#include "../support/judge/protocol.h"
#include <oslab/framework.h>
#define COURSE_ELF_MAX UINT64_C(1048576)
int oslab_elf_course_capacity(uint64_t *out);
int oslab_elf_course_hold(uint64_t leave, uint64_t *out_free);
int oslab_elf_course_release(void);
int oslab_elf_course_warm(void);
void oslab_elf_course_stop(const char *reason);
const char *oslab_elf_course_blocked(void);
#endif
