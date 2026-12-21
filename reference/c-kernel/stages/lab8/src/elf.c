/** @file
 * @brief 用同一张段表做两件事。parse 核对文件并填表，load_segment 按表中的范围逐页装入。
 *
 * 例如文件提供 5000 字节，段在内存中占 6000 字节，从页首开始要映射两张页。
 * 第一页从文件复制 4096 字节，第二页只复制 904 字节，其余字节都为零。
 * 判断入口时只算前 5000 字节，判断与下一段是否重叠则要算满两张页。
 */
#include "task.h"
#include "argv_stack.h"

/** @brief 课程接受的 ELF64 头部尺寸和程序头表容量。 */
enum {
    ELF_HEADER = 64,     /**< 文件头字节数，读其中任意字段前先检查文件长度。 */
    PROGRAM_HEADER = 56, /**< 每一项程序头的字节数，也是遍历时的步长。 */
    MAX_HEADERS = 16     /**< 程序头总数上限，包含不需要装载的描述项。 */
};

/** @brief 允许出现的程序头类型。其余类型在解析时一律拒绝。 */
enum {
    PT_NULL = 0,              /**< 空表项，直接略过。 */
    PT_LOAD = 1,              /**< 指定要复制的文件字节及其目标内存范围。 */
    PT_PHDR = 6,              /**< 描述程序头表本身，无须专门建立映射。 */
    PT_GNU_STACK = 0x6474e551 /**< 栈属性提示，本内核按课程约定单独建立读写栈。 */
};

/** @brief 允许的 PT_LOAD 权限，沿用 ELF 的位号，装入时再转换。 */
enum {
    ELF_R = 4,  /**< 只读数据。 */
    ELF_RX = 5, /**< 可读、可执行。入口必须指向此类段中由文件提供的字节。 */
    ELF_RW = 6  /**< 可读、可写的数据，不允许取指。 */
};

/** @brief 一项可装载段的记录。文件区间和内存区间可以不等长。超出文件数据的部分补零。 */
struct segment {
    uint64_t offset,   /**< 待复制数据相对文件开头的字节偏移。 */
        filesz;        /**< 文件实际提供的字节数。纯 BSS 段可以为零。 */
    uint64_t va,       /**< 页对齐的用户虚拟起点。 */
        page_end;      /**< 内存末端向上取整后的虚拟页首，不包含这一页。 */
    uint32_t flags;    /**< 程序头中的 ELF 权限，取 ELF_R、ELF_RX 或 ELF_RW。 */
};

/** @brief 暂存解析结果，所有段都通过验证后才据此分配用户页。 */
struct image {
    uint64_t entry;  /**< 第一条用户指令的虚拟地址，至少按两字节对齐。 */
    size_t count;    /**< 已收录的 PT_LOAD 数量，只有 loads 的前 count 项有效。 */
    struct segment loads[MAX_HEADERS];  /**< 按虚拟起点递增，页范围互不重叠。 */
};

/**
 * @brief 按小端序读一个 16 位字段，无需起点对齐。
 * @param p 已确认至少有两个可读字节的指针。
 * @return 低地址字节作低八位，后一字节作高八位，合成无符号值。
 */
static uint16_t u16(const uint8_t *p) {
    /* 低地址放低八位。先扩成 16 位再移动高字节，起点不必按半字对齐。 */
    return p[0] | (uint16_t)p[1] << 8;
}

/**
 * @brief 组合两个小端半字，避免未对齐的整字读取。
 * @param p 已确认至少有四个可读字节的指针。
 * @return 把高半字扩为 32 位后左移，再合入低半字得到的字段值。
 */
static uint32_t u32(const uint8_t *p) {
    /* 前两字节组成低半部，后两字节先扩到 32 位再左移，避免移位丢失高位。 */
    return u16(p) | (uint32_t)u16(p + 2) << 16;
}

/**
 * @brief 从两个小端 32 位值拼出地址或长度。
 * @param p 已确认至少有八个可读字节的指针。
 * @return 合并后的 64 位无符号值。先扩宽再移位以免丢掉高 32 位。
 */
static uint64_t u64(const uint8_t *p) {
    /* 先扩到 64 位再移 32 位，偏移超过 4 GiB 时高半部也能保留下来。 */
    return u32(p) | (uint64_t)u32(p + 4) << 32;
}

/**
 * @brief 检查用无符号加法计算区间末端时有没有回绕。
 * @param a 文件偏移或虚拟地址。
 * @param b 要加上的字节数。
 * @param out 存放运算结果，只有返回 true 时才能当作区间末端用。
 * @return 和不小于原起点时返回 true，否则加法已溢出。
 */
static bool add_ok(uint64_t a, uint64_t b, uint64_t *out) {
    /* 无符号加法按模回绕。和比第一个加数还小时，调用者不能拿这个结果当作区间末端。 */
    *out = a + b;
    return *out >= a;
}

/**
 * @brief 从一项 PT_LOAD 提取数据位置并核对整个映射范围。
 * @param p 已确认完整可读的 56 字节程序头。
 * @param size 整个 ELF 文件的字节数，用于限制文件内的源区间。
 * @param s 可写的段记录，只在成功后使用。
 * @return 文件和内存范围、对齐、权限及设备避让条件均满足时返回 true。
 */
static bool read_segment(const uint8_t *p, size_t size, struct segment *s) {
    /* 对照 ELF64 程序头的字节偏移。用户地址由 p_vaddr 决定，物理页由内核另行分配。 */
    s->flags = u32(p + 4);
    s->offset = u64(p + 8);
    s->va = u64(p + 16);
    s->filesz = u64(p + 32);
    uint64_t memsz = u64(p + 40), align = u64(p + 48);

    /* 文件可以不提供数据，例如整个段都是 BSS。内存里的段不能是空的。 */
    uint64_t file_end, end;
    if (s->filesz > memsz || memsz == 0 || !add_ok(s->offset, s->filesz, &file_end) ||
        file_end > size || !add_ok(s->va, memsz, &end))
        return false;
    if (s->va < USER_LOW || end > USER_GUARD || s->va % PAGE_BYTES)
        return false;
    /* p_align 为 0 或 1 时没有额外限制。更大时必须是二的幂，文件偏移和虚拟地址要同余。 */
    if (align > 1 && ((align & (align - 1)) || s->va % align != s->offset % align))
        return false;
    /* 只接受只读、读执行和读写三种组合，避免同一页既可写又可执行。 */
    if (s->flags != ELF_R && s->flags != ELF_RX && s->flags != ELF_RW)
        return false;

    /* 上面已经检查过栈下的保护页。向上取整后还要避开两张 S 态设备页。 */
    s->page_end = (end + PAGE_BYTES - 1) & ~(PAGE_BYTES - 1);
    if ((s->va <= OSLAB_RTC_BASE && OSLAB_RTC_BASE < s->page_end) ||
        (s->va <= OSLAB_UART0_BASE && OSLAB_UART0_BASE < s->page_end))
        return false;
    return true;
}

/**
 * @brief 检查课程支持的 ELF64 文件并建立段表，此时尚不分配用户页。
 * @param file 调用期间保持可读的 ELF 字节区。
 * @param size 文件字节数。
 * @param image 存放入口和可装入段，失败时其中的中间结果不可用。
 * @return 文件头、所有程序头和入口均通过检查时返回 true。
 */
static bool parse(const uint8_t *file, size_t size, struct image *image) {
    /** @brief 前四字节标识 ELF，随后三个 1 字节字段依次表示 64 位、小端序、版本 1。 */
    static const uint8_t magic[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    if (!file || size < ELF_HEADER || memcmp(file, magic, sizeof magic) != 0)
        return false;

    /* ET_EXEC、RISC-V、版本 1。对照规范中的文件头，核对两种表项的字节数。 */
    if (u16(file + 16) != 2 || u16(file + 18) != 243 || u32(file + 20) != 1 ||
        u16(file + 52) != ELF_HEADER || u16(file + 54) != PROGRAM_HEADER)
        return false;
    image->entry = u64(file + 24);
    image->count = 0;
    uint64_t phoff = u64(file + 32), phnum = u16(file + 56), phend;
    /* 先限制项数，确保表长乘法安全，再验证加法和文件上界。之后才能逐项取指针。 */
    if (!phnum || phnum > MAX_HEADERS || phoff < ELF_HEADER ||
        !add_ok(phoff, phnum * PROGRAM_HEADER, &phend) || phend > size)
        return false;

    bool entry_in_code = false;
    for (size_t i = 0; i < phnum; ++i) {
        const uint8_t *p = file + phoff + i * PROGRAM_HEADER;
        uint32_t type = u32(p);
        /* 跳过不需要装入内存的描述项，其余项必须是本内核能处理的 PT_LOAD。 */
        if (type == PT_NULL || type == PT_PHDR || type == PT_GNU_STACK)
            continue;
        struct segment *s = &image->loads[image->count];
        if (type != PT_LOAD || !read_segment(p, size, s))
            return false;

        /* 各段非空，按地址递增。只需跟前一个段比较，两段不能共用一张页。 */
        if (image->count && image->loads[image->count - 1].page_end > s->va)
            return false;
        ++image->count;

        /* 指令必须来自文件。补零区虽然也在 RX 页上，却不能当作入口。 */
        if (s->flags == ELF_RX && image->entry >= s->va && image->entry - s->va < s->filesz)
            entry_in_code = true;
    }
    /* 支持压缩指令时入口只需按两字节对齐。没有可执行段也无法通过此检查。 */
    return entry_in_code && image->entry % 2 == 0;
}

/**
 * @brief 每次给新段增加一页，文件数据用完后靠零页补齐剩余空间。
 * @param space 尚未交给任务的新空间。
 * @param file 与 parse 检查时一致的文件内容。
 * @param s 从该文件取得的有效段记录。
 * @return 成功返回 0。分配或映射失败立即返回负值，先前装好的页由上层随空间回收。
 */
static int load_segment(Space *space, const uint8_t *file, const struct segment *s) {
    /* ELF 的 R、X 位与接口位号不同。已验证的三种权限均可读，按需再加 X 或 W。 */
    uint64_t flags = OSLAB_MEM_USER | OSLAB_MEM_READ;
    if (s->flags == ELF_RX)
        flags |= OSLAB_MEM_EXEC;
    if (s->flags == ELF_RW)
        flags |= OSLAB_MEM_WRITE;

    for (uint64_t va = s->va; va < s->page_end; va += PAGE_BYTES) {
        /* within 是段内偏移。检查剩余文件长度再做减法，避免进入 BSS 后无符号下溢。 */
        size_t within = va - s->va;
        size_t n = within < s->filesz ? s->filesz - within : 0;
        if (n > PAGE_BYTES)
            n = PAGE_BYTES;
        /* 纯零页不构造文件指针。尾页只有前 n 字节来自文件，剩下的由零页保证。 */
        const void *source = n ? file + s->offset + within : NULL;
        int rc = space_new_page(space, va, flags, source, n);
        if (rc)
            return rc;
    }
    return 0;
}

/**
 * @brief 把已验证的程序段、参数栈和堆起点组合成一个尚未运行的程序。
 * @param file 调用期间稳定可读的 ELF 内容。
 * @param size 文件字节数。
 * @param argc 传给程序的参数个数。
 * @param args 包含 argc 项的内核数组，参数字节在装入期间须保持有效。
 * @param out 成功后接收空间、入口、初始栈指针和参数个数，接手空间的回收责任。
 * @return 成功返回 0。文件不合法返回 -OSLAB_ENOEXEC，参数不合法返回 -OSLAB_EINVAL，其余错误来自内存操作。
 */
int elf_load(const uint8_t *file, size_t size, size_t argc, const struct oslab_argument *args,
             struct loaded_program *out) {
    struct image image;
    if (!parse(file, size, &image))
        return -OSLAB_ENOEXEC;
    /* 用户页还未分配，先检查参数并算好所有用户地址，这一步失败无需回滚。 */
    struct initial_stack frame;
    if (!stack_layout(&frame, argc, args))
        return -OSLAB_EINVAL;

    Space *space;
    int rc = space_new(true, &space);
    if (rc)
        return rc;
    for (size_t i = 0; i < image.count && !rc; ++i)
        rc = load_segment(space, file, &image.loads[i]);
    /* 每一步只在上一步成功时开始。栈只给读写权限，栈下保护页不映射。 */
    if (!rc)
        rc = oslab_space_map_zeroed_range(space, USER_STACK_LOW, OSLAB_USER_STACK_SIZE / PAGE_BYTES,
                                          OSLAB_MEM_USER | OSLAB_MEM_READ | OSLAB_MEM_WRITE);
    if (!rc)
        rc = stack_write(space, &frame, args);
    /* 段按地址递增且至少有一个可执行段，最后一段页末就是安全的堆起点。 */
    if (!rc)
        rc = oslab_space_brk_init(space, image.loads[image.count - 1].page_end);

    /* 失败时私有页表记着已经接好的每一页。任务还没得到指向它的句柄。 */
    if (rc) {
        if (space_destroy(space))
            kernel_fail("无法回收装到一半的程序");
        return rc;
    }
    *out = (struct loaded_program){space, image.entry, frame.sp, argc};
    return 0;
}
