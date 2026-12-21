/** @file
 * @brief 从根表跟到 4 KiB 叶项。先读 walk，再沿着同一条路倒过来看 unmap_user。
 *
 * 一张表有 512 项，每项 8 字节，刚好占一张 4 KiB 页。把低 39 位虚拟地址分成
 * 9、9、9、12 四段，前三段依次选第 2、1、0 级表中的一项，最后一段选页内的字节。
 * 例如查 0x20ffe，三级下标是 0、0、32，偏移是 0xffe。再往后两个字节，
 * 虚拟地址就到了下一页，要重新查表，不能直接给原物理地址加 2。
 */
#include "memory.h"

/** @brief 有效位 V。硬件查到 V 为零的表项时不能继续翻译。 */
#define PTE_V UINT64_C(1)
/** @brief 读权限 R。从用户空间读取数据时要同时看 R 和 U。 */
#define PTE_R UINT64_C(2)
/** @brief 写权限 W。Sv39 将 W 为 1、R 为 0 的组合留作保留编码。 */
#define PTE_W UINT64_C(4)
/** @brief 执行权限 X，决定能否从该页取指。 */
#define PTE_X UINT64_C(8)
/** @brief 用户位 U。S 态专用设备页保持此位为零。 */
#define PTE_U UINT64_C(16)
/** @brief 访问位 A。建叶时预置，省去跟踪首次访问的工作。 */
#define PTE_A UINT64_C(64)
/** @brief 脏位 D。可写页预置此位，本内核不追踪哪些页已被写过。 */
#define PTE_D UINT64_C(128)
/** @brief 用 R、W、X 区分页表分支与叶项。还要另查 W 和 R 的组合是否合法。 */
#define PTE_LEAF (PTE_R | PTE_W | PTE_X)
/** @brief 取出 44 位物理页号的掩码。它在 satp 中从位 0 开始，在页表项中从位 10 开始。 */
#define PPN_MASK ((UINT64_C(1) << 44) - 1)

/** @brief 链接脚本给出的启动根表高半区地址。新根从这里复制内核区表项。 */
extern uint64_t __boot_page_tables_start[];

/**
 * @brief 生成指向下一级页表的有效项，也作为填写叶项时的底值。
 * @param pa 已按 4096 字节对齐的物理页首。
 * @return 把页号从地址的第 12 位移到表项的第 10 位，只置 V，暂不授予访问权限。
 */
static uint64_t pointer_pte(uint64_t pa) {
    /* 页内偏移占 12 位，表项低端的标志区占 10 位。只置 V 表示还要往下查一级。 */
    return ((pa >> 12) << 10) | PTE_V;
}

/**
 * @brief 取出页表项指向的页首。
 * @param pte 本内核填入的有效项，高位保留位为零。
 * @return 去掉低 10 位标志、补回 12 位零偏移后的物理地址，可能指向下级表或数据页。
 */
static uint64_t table_pa(uint64_t pte) {
    /* 去掉表项的标志区，再给页号补上 12 位零，得到页首物理地址。 */
    return (pte >> 10) << 12;
}

/**
 * @brief 取虚拟页号中负责选择本级表项的 9 位。
 * @param va 虚拟字节地址，低 12 位为页内偏移。
 * @param level 根表为 2，中间表为 1，叶项所在表为 0。
 * @return 该级页表中的下标，范围为 0 到 511。
 */
static size_t vpn(uint64_t va, unsigned level) {
    /* 先跳过页内偏移和更低各级的索引，再取九位，结果一定在 0 至 511 之间。 */
    return (size_t)((va >> (12 + level * 9)) & 511);
}

/**
 * @brief 在内核高半区取得一张页表的表项数组。
 * @param table 待检查的页首物理地址。
 * @return 归属为 PAGE_TABLE 时返回对齐的指针，只能在页仍归页表使用期间访问。否则返回 NULL。
 */
static volatile uint64_t *table_entries(uint64_t table) {
    /* 先核对整页归属，避免把普通数据中偶然出现的数当成下级表项。 */
    return physical_owned(table, PAGE_TABLE) ? kernel_ptr(table) : NULL;
}

/**
 * @brief 从已登记的页表中读取一个完整的 64 位表项。
 * @param table 页表的页首物理地址。
 * @param slot 表内下标，须小于 512。
 * @param value 可写的内核变量地址，仅成功时写入表项原值。
 * @return 成功返回 0。归属或下标不对返回 -5。
 */
static int table_read(uint64_t table, size_t slot, uint64_t *value) {
    volatile uint64_t *entries = table_entries(table);
    if (!entries || slot >= 512)
        return -5;
    /* volatile 让这次读取直接访问页表内存，按对齐的 64 位取出完整表项。 */
    *value = entries[slot];
    return 0;
}

/**
 * @brief 一次写入完整表项，调用者负责在需要时同步地址翻译。
 * @param table 页表的页首物理地址。
 * @param slot 表内下标，须小于 512。
 * @param value 按硬件格式编码的 64 位值，传 0 清除表项。
 * @return 成功返回 0。归属或下标不对返回 -5，不改页表。
 */
static int table_write(uint64_t table, size_t slot, uint64_t value) {
    volatile uint64_t *entries = table_entries(table);
    if (!entries || slot >= 512)
        return -5;
    /* 清除和安装都用一次对齐的整项写入，避免出现只改过半项的中间状态。 */
    entries[slot] = value;
    return 0;
}

/**
 * @brief 判断能否把一张下级表从树上摘下。
 * @param table 待扫描的页表物理地址。
 * @param empty 成功时写入判断结果，512 项全为零才是 true。
 * @return 成功返回 0。传入的页不属于页表时返回 -5。
 */
static int table_empty(uint64_t table, bool *empty) {
    volatile uint64_t *entries = table_entries(table);
    if (!entries)
        return -5;
    /* 找到第一个非零项就可以停。只要有一项还在用，整张表都要保留。 */
    size_t i = 0;
    while (i < 512 && entries[i] == 0)
        ++i;
    *empty = i == 512;
    return 0;
}

/**
 * @brief 检查用户映射的起点，尚不判断那里是否已有映射。
 * @param va 待映射或撤销的虚拟地址。
 * @return 地址在 [USER_LOW, USER_HIGH) 内且低 12 位为零时返回 true。
 */
static bool user_page(uint64_t va) {
    /* 右端地址不属于用户区。低 12 位必须全零，因为这里检查的是页首。 */
    return va >= USER_LOW && va < USER_HIGH && (va & 4095) == 0;
}

/**
 * @brief 判断本 hart 的硬件此刻是否在用这张根表。
 * @param space 根页仍有效的空间。
 * @return satp 低 44 位与根页的物理页号相同时返回 true。
 */
static bool active(Space *space) {
    /* 只比较根页号，satp 中的翻译模式等高位不参与物理页比较。 */
    return (satp_read() & PPN_MASK) == (space->root >> 12);
}

/**
 * @brief 同步当前根下的地址翻译，非活动根留到下次切入时同步。
 * @param space 刚修改过叶项或上级表项的空间。
 */
static void sync_if_active(Space *space) {
    /* 非叶项也可能发生变化，当前根要刷新全部翻译。 */
    if (active(space))
        tlb_all();
}

/**
 * @brief 需要换根时写 satp，再让本 hart 的旧地址翻译失效。
 * @param next 完整的 satp 寄存器值。新根须继续映射内核代码、栈和正在使用的数据。
 */
void space_activate_satp(uint64_t next) {
    if (satp_read() != next) {
        /* 写 satp 本身没有替我们清掉旧的地址翻译。这里紧接着执行 sfence.vma。 */
        __asm__ volatile("csrw satp, %0" ::"r"(next) : "memory");
        tlb_all();
    }
}

/** @brief 一次查表在某一级留下的记录。只有表和映射未被改动时才能据此回写。 */
struct path_entry {
    uint64_t table,  /**< 存放这个表项的页表物理地址。 */
        pte;         /**< 读出的完整表项，清除映射后还可据此取回原物理页号。 */
    size_t slot;     /**< 表内下标，范围为 0 到 511。 */
};

/**
 * @brief 沿三级页表查到一个 4 KiB 叶项，保留原路撤销所需的信息。
 * @param space 根页仍有效的空间。
 * @param va 待查的用户虚拟地址，允许带页内偏移。
 * @param path 成功时下标 2 为根表项，1 为中间项，0 为叶项。失败时不要使用部分结果。
 * @return 成功返回 0。越界返回 -22，缺项返回 -2，表页归属或结构异常返回 -5。
 */
static int walk(Space *space, uint64_t va, struct path_entry path[3]) {
    if (va < USER_LOW || va >= USER_HIGH)
        return -22;
    uint64_t table = space->root;
    /* 先用最高的 9 位索引根，再沿表项指向的物理页下降，每次只读一项。 */
    for (int level = 2; level >= 0; level--) {
        size_t slot = vpn(va, (unsigned)level);
        uint64_t pte;
        int rc = table_read(table, slot, &pte);
        if (rc != 0)
            return rc;
        if ((pte & PTE_V) == 0)
            return -2;
        /* 末级必须是合法叶项。上两级只接受页号和 V，避免把大页当成下一张表。 */
        if (level == 0) {
            if ((pte & PTE_LEAF) == 0 || ((pte & PTE_W) != 0 && (pte & PTE_R) == 0))
                return -5;
        } else if ((pte & ~((PPN_MASK << 10) | PTE_V)) != 0)
            return -5;
        /* 记下原表地址和槽位，再把表项中的物理地址用于下一级。 */
        path[level] = (struct path_entry){table, pte, slot};
        table = table_pa(pte);
    }
    return 0;
}

/**
 * @brief 查询一个虚拟字节对应的物理地址和权限，不切换当前根。
 * @param space 要查的空间。
 * @param va 用户区内的虚拟地址，不要求对齐。
 * @param out 成功时接收含偏移的物理地址、接口权限位和页大小。设备页没有 U 位。
 * @return 成功返回 0。空参数或地址越界返回 -22，无映射返回 -2，页表异常返回 -5。
 */
int space_lookup(Space *space, uint64_t va, struct oslab_mapping *out) {
    if (space == NULL || out == NULL)
        return -22;
    struct path_entry path[3];
    int rc = walk(space, va, path);
    if (rc != 0)
        return rc;
    uint64_t pte = path[0].pte;
    /* 低 12 位偏移沿用虚拟地址。R、W、X 右移一位，U 单独换成接口约定的位。 */
    *out = (struct oslab_mapping){table_pa(pte) | (va & 4095),
                                  ((pte & PTE_LEAF) >> 1) | ((pte & PTE_U) != 0 ? OSLAB_MEM_USER : 0), 4096};
    return 0;
}

/** @brief 接口把 R、W、X 放在低三位。硬件最低位是 V，所以填写叶项时要左移一位。 */
#define ACCESS (OSLAB_MEM_READ | OSLAB_MEM_WRITE | OSLAB_MEM_EXEC)

/**
 * @brief 筛选能编码成 Sv39 用户叶项的权限组合。
 * @param flags 接口使用的 R、W、X、U 标志。
 * @return 只包含这四种位，有 U 和至少一种访问权限，且可写时也可读，才返回 true。
 */
static bool valid_flags(uint64_t flags) {
    if ((flags & ~(ACCESS | OSLAB_MEM_USER)) || !(flags & OSLAB_MEM_USER) || !(flags & ACCESS))
        return false;
    /* 即使有其他权限也不能接受只写不读的组合。 */
    return !(flags & OSLAB_MEM_WRITE) || (flags & OSLAB_MEM_READ);
}

/**
 * @brief 沿根表补齐缺少的下级表，在最末级安装一个叶项。
 * @param space 持有根表的目标空间。
 * @param va 用户地址范围内的虚拟页首，也可以是预留的设备地址。
 * @param pa 已准备好的物理页首，本函数不改变它的归属。
 * @param bits 硬件格式的访问权限及可选的 U 位，V、A、D 由本函数设置。
 * @return 成功返回 0。已有映射返回 -17。建表失败撤回本次新建的分支，返回负错误码。
 */
static int map_leaf(Space *space, uint64_t va, uint64_t pa, uint64_t bits) {
    struct path_entry path[3];
    int rc = walk(space, va, path);
    /* 只在遇到缺项时补表。已有映射不能覆盖，损坏的路径也不能当成空闲。 */
    if (rc == 0)
        return -17;
    if (rc != -2)
        return rc;

    /** @brief 一条新路径最多补两张下级表，每接好一张就记下撤回它所需的地址和下标。 */
    struct {
        uint64_t parent,  /**< 保存新指针的父表物理地址。 */
            child;        /**< 本次新分配且已链接的下级表物理地址。 */
        size_t slot;      /**< 撤回时要清零的父表下标。 */
    } made[2];            /**< 依次记录通往第 1 级、第 0 级的新链接。 */

    size_t count = 0;
    uint64_t table = space->root;
    for (int level = 2; level > 0; level--) {
        size_t slot = vpn(va, (unsigned)level);
        uint64_t old;
        rc = table_read(table, slot, &old);
        if (rc != 0)
            goto rollback;
        /* 已有下级表可能同时服务别的地址，沿用即可，不能放进回滚记录。 */
        if ((old & PTE_V) != 0) {
            if ((old & PTE_LEAF) != 0) {
                rc = -5;
                goto rollback;
            }
            table = table_pa(old);
        } else {
            uint64_t child;
            rc = physical_alloc(PAGE_TABLE, &child);
            if (rc != 0)
                goto rollback;
            rc = table_write(table, slot, pointer_pte(child));
            if (rc != 0) {
                /* 父项还没有指向 child，它也没有进入 made，须在这里单独归还。 */
                (void)physical_free(child, PAGE_TABLE);
                goto rollback;
            }
            /* 只有父项已经写好，逆序拆除时才有链接可断开。 */
            made[count].parent = table;
            made[count].slot = slot;
            made[count].child = child;
            count++;
            table = child;
        }
    }
    /* 预置访问位。可写页还预置脏位。 */
    rc = table_write(table, vpn(va, 0),
                     pointer_pte(pa) | bits | PTE_A | ((bits & PTE_W) != 0 ? PTE_D : 0));
    if (rc == 0) {
        sync_if_active(space);
        return 0;
    }
rollback:
    /* 只拆刚接上的分支。先断开指针，刷新翻译，最后归还下级页表。 */
    while (count != 0) {
        count--;
        if (table_write(made[count].parent, made[count].slot, 0) != 0)
            kernel_fail("撤回页表链接失败");
        sync_if_active(space);
        if (physical_free(made[count].child, PAGE_TABLE) != 0)
            kernel_fail("归还新页表失败");
    }
    return rc;
}

/**
 * @brief 核对用户页归属和权限，再按硬件位号建立映射。
 * @param space 已经取得数据页归属的空间。
 * @param va 要建立映射的用户虚拟页首。
 * @param pa 已归该空间且尚未映射的数据页物理地址。
 * @param flags 接口格式的用户权限，须含 U。
 * @return 成功返回 0。地址或权限错误返回 -22，页不归本空间返回 -1，建表错误原样返回。
 */
static int map_user(Space *space, uint64_t va, uint64_t pa, uint64_t flags) {
    if (!user_page(va) || !valid_flags(flags))
        return -22;
    if (!physical_owned(pa, user_owner(space)))
        return -1;
    /* 检查通过后只移位访问权限。接口的 U 与硬件 U 的位号不同。 */
    return map_leaf(space, va, pa, ((flags & ACCESS) << 1) | PTE_U);
}

/**
 * @brief 撤销一项用户映射，沿查找路径回收不再需要的下级页表。
 * @param space 持有映射的空间。
 * @param va 要撤销的用户虚拟页首。
 * @param out 成功时接收仍归本空间的数据页物理地址，由上层移交或释放。
 * @return 成功返回 0。地址无效返回 -22，无映射或未置 U 返回 -2，内部错误向上传递。
 */
static int unmap_user(Space *space, uint64_t va, uint64_t *out) {
    if (!user_page(va))
        return -22;
    struct path_entry path[3];
    int rc = walk(space, va, path);
    if (rc != 0)
        return rc;
    /* 同一地址范围内也能查到 S 态设备页，必须先挡住对它们的撤销。 */
    if ((path[0].pte & PTE_U) == 0)
        return -2;
    rc = table_write(path[0].table, path[0].slot, 0);
    if (rc != 0)
        return rc;
    sync_if_active(space);
    /* 叶子已摘下。从最下层往上找，遇到还有别人在用的表就停。 */
    for (size_t level = 0; level < 2; level++) {
        bool empty;
        rc = table_empty(path[level].table, &empty);
        if (rc != 0)
            return rc;
        if (!empty)
            break;
        /* 先消除父表中的引用，再同步翻译。否则这张页重新分配后还可能被当作表读。 */
        rc = table_write(path[level + 1].table, path[level + 1].slot, 0);
        if (rc != 0)
            return rc;
        sync_if_active(space);
        rc = physical_free(path[level].table, PAGE_TABLE);
        if (rc != 0)
            return rc;
    }
    /* 数据页还在。调用者可以把它映到另一个地址。 */
    *out = table_pa(path[0].pte);
    return 0;
}

/**
 * @brief 递归清空已停用的私有页表，保留传入的表页本身。
 * @param space 用根页号标识数据页归属的空间。
 * @param table 已排除共享分支的页表物理地址。
 * @param level 当前级数，从根的 2 逐层减到 0。
 * @return 成功返回 0。结构或归属错误时停止并返回负值，已回收的页不会恢复。
 */
static int reclaim(Space *space, uint64_t table, unsigned level) {
    for (size_t slot = 0; slot < 512; slot++) {
        uint64_t pte;
        int rc = table_read(table, slot, &pte);
        if (rc != 0)
            return rc;
        /* 无效项没有可回收的子树。 */
        if ((pte & PTE_V) == 0)
            continue;
        uint64_t pa = table_pa(pte);
        if ((pte & PTE_LEAF) == 0) {
            if (level == 0)
                return -5;
            /* 等子树清空才移除父指针。递归调用不会释放它自己的入口表。 */
            rc = reclaim(space, pa, level - 1);
            if (rc == 0)
                rc = table_write(table, slot, 0);
            if (rc == 0)
                rc = physical_free(pa, PAGE_TABLE);
        } else {
            if (level != 0)
                return -5;
            /* 时钟和串口地址属于设备，不能当作页池数据页归还。 */
            rc = (pa == OSLAB_RTC_BASE || pa == OSLAB_UART0_BASE)
                     ? 0
                     : physical_free(pa, user_owner(space));
            if (rc == 0)
                rc = table_write(table, slot, 0);
        }
        if (rc != 0)
            return rc;
    }
    return 0;
}

/**
 * @brief 回收整个私有地址空间。调用前须切走根表并取得销毁权。
 * @param space 要释放的空间，成功后这个指针失效。
 * @return 成功返回 0。空指针返回 -22，根仍活动返回 -16，回收遇到内部错误时返回负值。
 */
int space_destroy(Space *space) {
    if (space == NULL)
        return -22;
    if (active(space))
        return -16;

    /* 共享的内核与设备子树仍要给其他空间用，只清根表里的指针。 */
    for (size_t slot = 256; slot < 260; slot++) {
        int rc = table_write(space->root, slot, 0);
        if (rc != 0)
            return rc;
    }
    /* 回收数据页时要用根页号查归属。因此最后才释放根页和内核堆上的描述对象。 */
    int rc = reclaim(space, space->root, 2);
    if (rc == 0)
        rc = physical_free(space->root, PAGE_TABLE);
    if (rc == 0)
        oslab_heap_free(space);
    return rc;
}

/**
 * @brief 构造私有根，接好 S 态仍要访问的设备与内核映射。
 * @param task_owned 为 true 时把销毁权留给管理该程序的任务。
 * @param out 成功时接收新空间指针，调用者之后负责安排销毁。
 * @return 成功返回 0。输出为空返回 -22，内存不足返回 -12，建表失败清理已建部分并返回原错误。
 */
int space_new(bool task_owned, Space **out) {
    if (out == NULL)
        return -22;
    Space *space = oslab_heap_alloc(sizeof(*space), 0);
    if (space == NULL)
        return -12;
    /* 先把描述对象清零，再单独申请按页对齐的根。物理页分配器已经清空所有表项。 */
    memset(space, 0, sizeof(*space));
    space->task_owned = task_owned;
    int rc = physical_alloc(PAGE_TABLE, &space->root);
    if (rc != 0) {
        oslab_heap_free(space);
        return rc;
    }
    /* 先给 S 态留下时钟和串口，二者都不置 U 位。低地址 RAM 的同址映射不能照搬。 */
    rc = map_leaf(space, OSLAB_RTC_BASE, OSLAB_RTC_BASE, PTE_R | PTE_W);
    if (rc == 0)
        rc = map_leaf(space, OSLAB_UART0_BASE, OSLAB_UART0_BASE, PTE_R | PTE_W);
    /* 只复制启动根的四个高半区表项。对应的下级表留在原处，由所有根共用。 */
    if (rc == 0)
        for (size_t slot = 256; slot < 260; slot++) {
            rc = table_write(space->root, slot, __boot_page_tables_start[slot]);
            if (rc != 0)
                break;
        }
    if (rc != 0) {
        /* out 尚未发布，失败路径仍独占这个空间，可以统一从根向下回收。 */
        (void)space_destroy(space);
        return rc;
    }
    *out = space;
    return 0;
}

/**
 * @brief 取一张零页，在高半区填入开头的字节，再按最终权限交给用户。
 * @param space 新页所属的空间。
 * @param va 要映射的用户虚拟页首。
 * @param flags 含 U 的接口权限，复制初值时无须临时授予用户写权限。
 * @param source 仅在调用期间借用的内核数据，长度为零时可以是 NULL。
 * @param length 从页首开始复制的字节数，至多 4096，其余字节保留为零。
 * @return 成功返回 0。参数、分配或建表失败返回负值，未映射成功的新页会归还。
 */
int space_new_page(Space *space, uint64_t va, uint64_t flags, const void *source,
                   size_t length) {
    if (space == NULL || length > 4096 || (length != 0 && source == NULL))
        return -22;
    uint64_t pa;
    int rc = physical_alloc(user_owner(space), &pa);
    if (rc != 0)
        return rc;
    /* 先按内核地址填数据。即使目标页最终只有读、执行权限，也能装入指令。 */
    if (length != 0)
        memcpy(kernel_ptr(pa), source, length);
    rc = map_user(space, va, pa, flags);
    /* 建表过程只负责拆掉新表，数据页仍由申请它的这一层归还。 */
    if (rc != 0 && physical_free(pa, user_owner(space)) != 0)
        kernel_fail("归还用户页失败");
    return rc;
}

/**
 * @brief 给一段连续的用户虚拟地址逐页分配零页，物理页不必相邻。
 * @param space 要扩充映射的空间。
 * @param va 非空区间的起始虚拟页首。
 * @param count 页数，为零时只检查权限。
 * @param flags 所有新页共同使用的接口权限。
 * @return 成功返回 0。参数错误返回 -22，冲突返回 -17，分配失败回滚新增页并返回原错误。
 */
static int zero_range(Space *space, uint64_t va, uint64_t count, uint64_t flags) {
    if (!valid_flags(flags))
        return -22;
    if (count == 0)
        return 0;
    /* 先以剩余容量除以页大小，再比较页数，避免先做 count * 4096 时溢出。 */
    if (!user_page(va) || count > (USER_HIGH - va) / 4096)
        return -22;
    /* 先查完整个区间。最后一页已有映射时，前面连一张也不用分配。 */
    uint64_t end = va + count * 4096;
    struct oslab_mapping mapping;
    for (uint64_t address = va; address < end; address += 4096) {
        int rc = space_lookup(space, address, &mapping);
        if (rc != -2)
            return rc == 0 ? -17 : rc;
    }
    /* 确认整段没有冲突后再逐页提交。新建失败的那一页由 space_new_page 清理。 */
    for (uint64_t address = va; address < end; address += 4096) {
        int rc = space_new_page(space, address, flags, NULL, 0);
        if (rc == 0)
            continue;
        /* 第 k 张申请失败，前 k-1 张按相反次序撤销。 */
        while (address > va) {
            address -= 4096;
            uint64_t pa;
            if (unmap_user(space, address, &pa) != 0 ||
                physical_free(pa, user_owner(space)) != 0)
                kernel_fail("回滚用户范围失败");
        }
        return rc;
    }
    return 0;
}

/**
 * @brief 建立由接口调用者自行销毁的空间，暂不切换到该根。
 * @param out 对齐、可写的句柄存放位置，只在创建成功后更新。
 * @return 成功返回 0。空输出返回 -22，分配或建表失败返回相应负错误码。
 */
int32_t oslab_space_create(void **out) {
    if (out == NULL)
        return -22;
    Space *space;
    int rc = space_new(false, &space);
    /* 用局部变量接住新指针，只有完整构造成功才交给外部。 */
    if (rc == 0)
        *out = space;
    return rc;
}

/**
 * @brief 检查调用者能否销毁句柄对应的空间。
 * @param handle 有效空间句柄，成功后不能继续使用。
 * @return 成功返回 0。空句柄返回 -22，借自任务的句柄返回 -1，活动根返回 -16。
 */
int32_t oslab_space_destroy(void *handle) {
    Space *space = handle;
    /* 借用句柄可以操作空间，销毁权仍由持有者保留。 */
    return space == NULL ? -22 : space->task_owned ? -1 : space_destroy(space);
}

/**
 * @brief 把调用者已有的物理页交给用户空间，保留其中的字节。
 * @param handle 接收该页的非空空间句柄。
 * @param va 用户虚拟页首，须空闲且按页对齐。
 * @param pa 调用者持有的普通页首物理地址。
 * @param flags 含 U 和至少一种访问权限，有 W 必须有 R。
 * @return 成功返回 0。参数或归属无效返回 -22，冲突返回 -17。建表失败时该页仍归调用者。
 */
int32_t oslab_space_map(void *handle, uint64_t va, uint64_t pa, uint64_t flags) {
    Space *space = handle;
    if (space == NULL || !valid_flags(flags))
        return -22;
    /* 失败时把归属改回来。即使遇到重复映射，这张页仍可由调用者释放。 */
    if (physical_transfer(pa, PAGE_CALLER, user_owner(space)) != 0)
        return -22;
    int rc = map_user(space, va, pa, flags);
    if (rc != 0 && physical_transfer(pa, user_owner(space), PAGE_CALLER) != 0)
        kernel_fail("无法把物理页还给调用者");
    return rc;
}

/**
 * @brief 撤销映射并把数据页的释放权交还给调用者。
 * @param handle 拥有该映射的有效句柄。
 * @param va 用户虚拟页首，不能用来撤销 S 态设备映射。
 * @param out 对齐、可写的结果地址，仅成功时写入可再次映射或释放的页首物理地址。
 * @return 成功返回 0。参数错误返回 -22，无对应用户映射返回 -2，内部错误向上传递。
 */
int32_t oslab_space_unmap(void *handle, uint64_t va, uint64_t *out) {
    Space *space = handle;
    if (space == NULL || out == NULL)
        return -22;
    uint64_t pa;
    int rc = unmap_user(space, va, &pa);
    /* 只有页表已断开引用，才把页变回可由调用者释放的普通页。 */
    if (rc == 0)
        rc = physical_transfer(pa, user_owner(space), PAGE_CALLER);
    if (rc == 0)
        *out = pa;
    return rc;
}

/**
 * @brief 查询单个地址，不分配物理页，也不改变归属。
 * @param handle 待查空间的有效句柄。
 * @param va 用户区内任意字节的虚拟地址。
 * @param out 成功时写入含偏移的物理地址、权限和页大小。要判断用户访问权还须检查 U。
 * @return 成功返回 0，缺项返回 -2，参数错误返回 -22，页表异常返回 -5。
 */
int32_t oslab_space_lookup(void *handle, uint64_t va, struct oslab_mapping *out) {
    /* 查询允许给出页内地址，不要在入口提前对齐，否则会丢失返回物理地址的低位。 */
    return space_lookup(handle, va, out);
}

/**
 * @brief 在指定空间中一次建立一段连续的零页映射。
 * @param handle 目标空间的非空句柄。
 * @param va 区间非空时须为用户虚拟页首。
 * @param count 以 4 KiB 页为单位，为 0 时仍须给出有效句柄和权限。
 * @param flags 各页统一使用的用户访问权限。
 * @return 成功返回 0。参数错误、冲突或分配失败返回负值，保留原有映射。
 */
int32_t oslab_space_map_zeroed_range(void *handle, uint64_t va, uint64_t count,
                                     uint64_t flags) {
    /* 先排除空句柄，页数、权限和失败后回收已建映射的工作集中在 zero_range。 */
    return handle == NULL ? -22 : zero_range(handle, va, count, flags);
}

/**
 * @brief 选取本 hart 即将使用的 Sv39 根表，切换后仍在内核中执行。
 * @param handle 有效的目标空间句柄，传 NULL 切回启动根。切走前不得销毁当前根。
 * @return 完成后返回 0。根不变时沿用现有的地址翻译。
 */
int32_t oslab_space_activate(void *handle) {
    Space *space = handle;
    /* 启动根是链接符号，先减去高半区偏移。普通空间的 root 已经是物理地址。 */
    uint64_t root =
        space == NULL ? (uint64_t)__boot_page_tables_start - KERNEL_OFFSET : space->root;
    /* satp 高四位写 8 选择 Sv39，地址空间标识取 0，低位只放根页号。 */
    space_activate_satp((UINT64_C(8) << 60) | (root >> 12));
    return 0;
}

/**
 * @brief 登记用户堆的最低地址和当前堆尾，初始大小为零，不分配页。
 * @param handle 待初始化的有效空间句柄。
 * @param initial 按页对齐的字节地址，范围从 USER_LOW 到 USER_GUARD，包含两端。
 * @return 成功返回 0。空句柄或地址不合法返回 -22，重复初始化返回 -17，原记录不变。
 */
int32_t oslab_space_brk_init(void *handle, uint64_t initial) {
    Space *space = handle;
    if (space == NULL || initial < USER_LOW || initial > USER_GUARD || (initial & 4095) != 0)
        return -22;
    if (space->heap_ready)
        return -17;
    /* 所有检查都通过后才一起设置三个字段，此时区间 [initial, initial) 为空。 */
    space->heap_ready = true;
    space->heap_min = initial;
    space->heap_break = initial;
    return 0;
}

/**
 * @brief 查询或按字节调整用户堆的右端点，堆内不包括该地址。
 * @param handle 已初始化堆的有效空间句柄。
 * @param requested 为 0 时查询，否则指定目标堆尾，允许从 heap_min 到 USER_GUARD。
 * @return 成功返回实际堆尾。越界、冲突或内存不足时返回原值，空句柄或未初始化返回 0。
 */
uint64_t oslab_space_brk(void *handle, uint64_t requested) {
    Space *space = handle;
    if (space == NULL || !space->heap_ready)
        return 0;
    uint64_t old = space->heap_break;
    if (requested == 0 || requested == old || requested < space->heap_min ||
        requested > USER_GUARD)
        return old;
    /* 堆尾挪动一个字节，有时跨过了页边界，有时整张页都能沿用。 */
    uint64_t old_end = (old + 4095) & ~UINT64_C(4095),
             new_end = (requested + 4095) & ~UINT64_C(4095);
    if (new_end > old_end) {
        /* 只给新覆盖的整页建立可读写的用户映射，遇到别的映射也不能覆盖。 */
        if (zero_range(space, old_end, (new_end - old_end) / PAGE_BYTES,
                       OSLAB_MEM_READ | OSLAB_MEM_WRITE | OSLAB_MEM_USER) != 0)
            return old;
    } else {
        /* 从新上界开始回收。两次取整上界相等时循环为空，原页里的数据保持不变。 */
        for (uint64_t address = new_end; address < old_end; address += 4096) {
            uint64_t pa;
            if (unmap_user(space, address, &pa) != 0 ||
                physical_free(pa, user_owner(space)) != 0)
                kernel_fail("回收用户堆失败");
        }
    }
    /* 页表和归属都处理完才提交精确到字节的新堆尾。 */
    space->heap_break = requested;
    return requested;
}
