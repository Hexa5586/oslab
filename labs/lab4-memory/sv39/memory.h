/* 测试程序持有空间句柄。要知道某个地址能否读写，就用下面的接口查询并试一次。 */
#ifndef OSLAB_MEMORY_H
#define OSLAB_MEMORY_H
#include "../../lab3-traps/include/user-entry.h"
#include <stdint.h>

#define OSLAB_MEM_READ  UINT64_C(1)
#define OSLAB_MEM_WRITE UINT64_C(2)
#define OSLAB_MEM_EXEC  UINT64_C(4)
#define OSLAB_MEM_USER  UINT64_C(8)

struct oslab_mapping {
    uint64_t physical;    /* 已经加上待查地址在页内的偏移。 */
    uint64_t permissions; /* 上述四个标志的组合。 */
    uint64_t page_bytes;  /* 普通用户页为 4096 字节。 */
};

int32_t oslab_page_alloc(uint64_t *physical);
int32_t oslab_page_free(uint64_t physical);

/* 创建失败时保留 *space。销毁前先切到别的根表。 */
int32_t oslab_space_create(void **space);
int32_t oslab_space_destroy(void *space);

/* 映射成功，物理页归空间所有。撤销映射成功，原页归还调用者。 */
int32_t oslab_space_map(void *space, uint64_t va, uint64_t pa, uint64_t permissions);
int32_t oslab_space_unmap(void *space, uint64_t va, uint64_t *physical);
int32_t oslab_space_lookup(void *space, uint64_t va, struct oslab_mapping *mapping);

/* 新页全部清零。中途失败，撤销本次新增的映射，归还数据页和新用的页表页。 */
int32_t oslab_space_map_zeroed_range(void *space, uint64_t va, uint64_t pages, uint64_t permissions);

/* 先检查整段。成功返回字节数，不可访问返回 -14，地址相加溢出返回 -75。 */
int64_t oslab_space_copy_in(void *space, void *destination, uint64_t user_va, uint64_t length);
int64_t oslab_space_copy_out(void *space, uint64_t user_va, const void *source, uint64_t length);

/* 传 NULL 时切回启动页表。 */
int32_t oslab_space_activate(void *space);

/**
 * @brief 运行到 exit 或同步异常，恢复原来的 S 态上下文。页表根没变时不刷新 TLB。
 * @param space 在本次调用期间保持有效的地址空间。
 * @param entry 首条用户指令的虚拟地址，须为 2 的倍数。
 * @param sp 初始用户栈顶，须为 16 的倍数。
 * @param out 接收退出状态和原因的内核可写对象。
 * @return 未进入 U 态时返回负 errno，保留 out。进入后返回 0，由 out 区分退出和故障。
 */
int32_t oslab_space_execute(void *space, uint64_t entry, uint64_t sp,
                            struct oslab_user_result *out);
#endif
