/* 仅记录课程对象明确仍持有的资源，不窥探内核私有状态或强制回收。 */
extern const char *oslab_elf_course_blocked(void);
static const char *blocked_reason;
const char *oslab_judge_core_services_block_reason(void) {
    return blocked_reason ? blocked_reason : oslab_elf_course_blocked();
}
void oslab_judge_core_services_stop(const char *reason) {
    blocked_reason = reason;
}
