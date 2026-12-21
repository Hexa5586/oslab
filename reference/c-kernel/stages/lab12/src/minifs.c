/** @file
 * @brief MiniFS 的每个文件都占一个固定的数据槽。删除 notes 只清空目录项的前 56 字节。
 * 别人再来创建文件，仍然要靠最后 8 字节找到这块空间。
 */

#include "services.h"

/** @brief 镜像头的字节数。读取任一头字段前，先确认镜像至少有这么长。 */
#define HEADER OSLAB_MINIFS_HEADER_SIZE
/** @brief 文件项表相对镜像起点的字节偏移，第 0 项从这里开始。 */
#define TABLE OSLAB_MINIFS_ENTRY_TABLE_OFFSET
/** @brief 每个文件项固定占 64 字节，空闲项也占相同空间。 */
#define ENTRY OSLAB_MINIFS_ENTRY_SIZE
/** @brief 名称区最多容纳 48 字节。另有长度字段，满长名称也无需终止符。 */
#define NAME OSLAB_MINIFS_NAME_BYTES
/** @brief 数据区起点偏移和各槽容量的对齐单位，均为 4096 字节的整数倍。 */
#define ALIGN OSLAB_MINIFS_DATA_ALIGNMENT

/** @brief 以下偏移都从一个 64 字节文件项的第 0 字节起算。 */
enum {
    FILE_LENGTH = 4, /**< 文件实际长度所在处，按小端存储 32 位字节数。 */
    FILE_NAME = 8, /**< 名称区起点。有效字节数记在项内偏移 1 处，剩余位置填零。 */
    SLOT_OFFSET = 56, /**< 数据槽起点字段。读出的 32 位偏移相对于镜像开头。 */
    SLOT_CAPACITY = 60, /**< 槽容量字段，单位为字节。这里的上限不随文件长度改变。 */
};

/** @brief 一次挂载保留的最少信息，后续查表沿用挂载时验证过的布局。 */
struct filesystem {
    uint8_t *image; /**< 挂载者借给内核的可写镜像首地址，NULL 表示未挂载。 */
    size_t count, ordinary; /**< count 是含空项的槽数，ordinary 是普通槽的容量，单位为字节。 */
};

/** @brief 所有任务共享的当前根。初值全零，只有挂载成功或卸载时才整体替换。 */
static struct filesystem root;

/**
 * @brief 从可能未对齐的镜像读取小端 16 位字段。
 * @param p 字段首地址，调用者保证后面至少有 2 个可读字节。
 * @return 最低地址提供低八位，返回两字节拼成的无符号数。
 */
static uint16_t le16(const uint8_t *p) {
    /* 例如 02 00 编码版本 2，低地址的 02 不移位。 */
    return (uint16_t)p[0] | (uint16_t)p[1] << 8;
}

/**
 * @brief 按字节读取小端 32 位字段，避免对未对齐地址直接解引用。
 * @param p 至少有 4 个可读字节的字段首地址。
 * @return 按主机整数表示返回解码结果。
 */
static uint32_t le32(const uint8_t *p) {
    /* 先扩宽成无符号数再左移，最高字节大于 127 时也能安全放进高八位。 */
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/**
 * @brief 解码镜像头中的小端 64 位偏移或长度。
 * @param p 至少有 8 个可读字节的字段首地址。
 * @return 前四个字节作低半部，后四个字节扩宽后移到高半部。
 */
static uint64_t le64(const uint8_t *p) {
    /* 小端字段的高半部从 p + 4 开始，先转成 64 位再移到高半部。 */
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

/**
 * @brief 按小端序更新镜像中的 32 位字段，无需地址对齐。
 * @param p 字段起点，须能连续写入 4 字节。
 * @param n 已确认可用 32 位表示的新值。
 */
static void put32(uint8_t *p, uint32_t n) {
    /* 每次移走已经写出的低位，再截取接下来的八位。 */
    for (unsigned i = 0; i < 4; i++)
        p[i] = (uint8_t)(n >> (8 * i));
}

/**
 * @brief 检查镜像的保留区或补齐区是否全部为零。
 * @param p 待查区间首地址。
 * @param n 可读字节数，允许为 0。
 * @return 遇到首个非零字节立即返回 false，空区间和全零区间返回 true。
 */
static bool zero(const uint8_t *p, size_t n) {
    /* 填充可能恰好为空，此时不会读取末尾之后的地址。 */
    for (size_t i = 0; i < n; i++)
        if (p[i])
            return false;
    return true;
}

/**
 * @brief 按 MiniFS 的 ASCII 规则识别名称字符。
 * @param c 待判定的单个字节。
 * @return 只对大小写英文字母和十进制数字返回 true。
 */
static bool alnum(uint8_t c) {
    /* 直接比较三个 ASCII 区间，字母间的标点不会混入。 */
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/**
 * @brief 检查名称长度、首字符和其余字符，按字节处理，不扫描终止符。
 * @param name 内核中的名称起点，长度合规时须能读取 n 字节。
 * @param n 名称占用的字节数，合法范围是 1 到 NAME。
 * @return 首字节为字母或数字、后续只额外允许点、下划线和短横线时返回 true。
 */
static bool valid_name(const uint8_t *name, size_t n) {
    /* 先判断长度再读首字节。镜像中声明的长度也可能超过整个名称区。 */
    if (!n || n > NAME || !alnum(name[0]))
        return false;
    for (size_t i = 1; i < n; i++)
        if (!alnum(name[i]) && name[i] != '.' && name[i] != '_' && name[i] != '-')
            return false;
    return true;
}

/**
 * @brief 按固定步长计算已挂载镜像中一个文件项的位置。
 * @param i 从 0 开始且小于 root.count 的槽号，调用者负责保证范围。
 * @return 返回指向镜像内部的可写指针，换根或卸载后失效。
 */
static uint8_t *entry(size_t i) {
    /* 先跨过镜像头，再跳过 i 个等长的文件项，空槽也要计算在内。 */
    return root.image + TABLE + i * ENTRY;
}

/**
 * @brief 检查完整镜像，通过后才换根。中途出错时旧根仍然可用。
 * @param image 挂载者提供的连续可读写内存，挂载期间须保持有效并交给内核独占使用。
 * @param bytes 从镜像头到最后一槽末尾的总字节数，不含链接时预留的空白。
 * @return 成功返回 0。地址范围、头、文件项、名称或槽布局不合法均返回 -EINVAL。
 */
int32_t oslab_minifs_mount(void *image, uint64_t bytes) {
    uint8_t *p = image;
    /** @brief 识别格式的八个字节，包含末尾的零。仅魔数相同还不足以确定布局。 */
    static const uint8_t magic[8] = OSLAB_MINIFS_MAGIC_INITIALIZER;
    /* 先排除头部截断和末地址回绕，后面才能安全地对 p 加偏移。 */
    if (!p || bytes < HEADER || bytes > INT64_MAX || bytes > UINT64_MAX - (uintptr_t)p)
        return -OSLAB_EINVAL;
    /* 核对版本、各字段宽度、表起点以及头部最后 16 个保留字节。 */
    if (memcmp(p, magic, 8) || le16(p + 8) != OSLAB_MINIFS_VERSION || le16(p + 10) != HEADER ||
        le16(p + 12) != ENTRY || le16(p + 14) != NAME || le64(p + 24) != TABLE ||
        !zero(p + 48, 16))
        return -OSLAB_EINVAL;

    /* 从镜像头取出总项数和普通槽容量。表末尾到数据区之间的填充也要算进边界检查。 */
    size_t count = le32(p + 16), ordinary = le32(p + 20);
    /* 先给对齐最多增加的 ALIGN - 1 字节留出空间，再反推能安全相乘的最大项数。 */
    if (!count || ordinary < ALIGN || ordinary % ALIGN ||
        count > (SIZE_MAX - TABLE - (ALIGN - 1)) / ENTRY)
        return -OSLAB_EINVAL;
    size_t table_end = TABLE + count * ENTRY,
           data = (table_end + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    /* 先确认对齐后的边界没有超过镜像，最后才读表与数据区之间的填充。 */
    if (data > bytes || le64(p + 32) != data || le64(p + 40) != bytes ||
        !zero(p + table_end, data - table_end))
        return -OSLAB_EINVAL;

    /* next 是下一槽必须从哪里开始。这样从头走到尾，重叠、空洞和尾部多出的字节都能发现。 */
    uint64_t next = data;
    for (size_t i = 0; i < count; i++) {
        uint8_t *e = p + TABLE + i * ENTRY;
        uint64_t start = le32(e + SLOT_OFFSET), capacity = le32(e + SLOT_CAPACITY);
        /* 短路判断保证 start 等于已知未越界的 next 后，才用 bytes - start 检查剩余空间。 */
        if (start != next || capacity < ALIGN || capacity % ALIGN || capacity > bytes - start)
            return -OSLAB_EINVAL;
        next = start + capacity;
        /* 空项仍占一个数据槽。只要求前 56 字节归零，最后 8 字节保留已经核对过的布局。 */
        if (e[0] == OSLAB_MINIFS_ENTRY_STATE_FREE) {
            if (!zero(e, SLOT_OFFSET))
                return -OSLAB_EINVAL;
            continue;
        }
        /* 已用项中的文件长度不能超过槽容量。先验证 n，再用 NAME - n 计算补零长度。 */
        size_t n = e[1];
        if (e[0] != OSLAB_MINIFS_ENTRY_STATE_USED || !zero(e + 2, 2) ||
            le32(e + FILE_LENGTH) > capacity || !valid_name(e + FILE_NAME, n) ||
            !zero(e + FILE_NAME + n, NAME - n))
            return -OSLAB_EINVAL;
        /* 前面的名字都查过长度了，逐项比较就能发现重名。 */
        for (size_t j = 0; j < i; j++) {
            uint8_t *prior = p + TABLE + j * ENTRY;
            if (prior[0] == OSLAB_MINIFS_ENTRY_STATE_USED && prior[1] == n &&
                !memcmp(prior + FILE_NAME, e + FILE_NAME, n))
                return -OSLAB_EINVAL;
        }
    }
    if (next != bytes)
        return -OSLAB_EINVAL;

    /* 从这一行开始，lookup 才会看到新镜像。 */
    root = (struct filesystem){p, count, ordinary};
    return 0;
}

/**
 * @brief 解除内核对当前镜像的借用。镜像由挂载者保管，这里不释放也不清除文件内容。
 * @return 始终返回 0，重复卸载同样成功。
 */
int32_t oslab_minifs_unmount(void) {
    /* 连同项数清零，此后查表循环不再进入，旧镜像本身仍留在调用者手里。 */
    root = (struct filesystem){0};
    return 0;
}

/**
 * @brief 在当前根中逐槽寻找同名的已用项。
 * @param name 已校验过的内核名称字节。
 * @param n 有效名称长度，单位为字节。
 * @return 返回镜像内的项指针，未挂载或没有匹配项返回 NULL。
 */
static uint8_t *find(const uint8_t *name, size_t n) {
    /* 未挂载时 count 为 0。只在名称等长时比较内容，避免把 cat 当作 cat-notes。 */
    for (size_t i = 0; i < root.count; i++) {
        uint8_t *e = entry(i);
        if (e[0] == OSLAB_MINIFS_ENTRY_STATE_USED && e[1] == n &&
            !memcmp(e + FILE_NAME, name, n))
            return e;
    }
    return NULL;
}

/**
 * @brief 借出文件的只读内容。文件被修改、换根或卸载后不能继续使用旧指针。
 * @param name 内核中的名称字节，不含终止符。
 * @param n 名称的字节数，应在 1 到 NAME 之间。
 * @param out 接收镜像内的文件起点。与 bytes 一样须是独立、可写的内核输出位置。
 * @param bytes 接收实际文件字节数，空文件也可查找成功。
 * @return 成功返回 0，参数非法返回 -EINVAL，未挂载或无此文件返回 -ENOENT。
 */
int32_t oslab_minifs_lookup(const uint8_t *name, uint64_t n, const uint8_t **out,
                            uint64_t *bytes) {
    /* 先确认两个输出都能接收结果。任一个为空就直接返回，否则先清空，以免失败时留下旧指针。 */
    if (!out || !bytes)
        return -OSLAB_EINVAL;
    *out = NULL;
    *bytes = 0;
    if (!name || !valid_name(name, n))
        return -OSLAB_EINVAL;
    uint8_t *e = find(name, n);
    if (!e)
        return -OSLAB_ENOENT;
    /* 槽内可能还有文件缩短前的旧数据，只借出当前长度覆盖的那一段。 */
    *out = root.image + le32(e + SLOT_OFFSET);
    *bytes = le32(e + FILE_LENGTH);
    return 0;
}

/**
 * @brief 按显式长度取出并校验一个用户文件名。改名的两个名称都走这里。
 * @param space 当前任务的用户地址空间。
 * @param address 用户提供的名称首地址，可跨页。
 * @param n 有效字节数，不含终止符。
 * @param name 内核暂存区，成功后只有前 n 字节可作名称使用。
 * @return 成功返回 0，空名或非法字符返回 -EINVAL，过长返回 -ENAMETOOLONG，地址错误沿用复制结果。
 */
static int copy_name(Space *space, uint64_t address, size_t n, uint8_t name[NAME]) {
    if (!n)
        return -OSLAB_EINVAL;
    if (n > NAME)
        return -OSLAB_ENAMETOOLONG;
    /* 先限制长度，保证固定数组装得下。内容进入内核后再按同一份副本判断字符。 */
    int rc = user_copy_in(space, name, address, n);
    if (rc)
        return rc;
    return valid_name(name, n) ? 0 : -OSLAB_EINVAL;
}

/**
 * @brief 只改名称及名称长度，保留文件长度、数据槽的位置和容量。
 * @param e 已定位的可写文件项。
 * @param name 与文件项不重叠的合法新名称。
 * @param n 新名称有效字节数，最多 NAME 字节。
 */
static void set_name(uint8_t *e, const uint8_t *name, size_t n) {
    e[1] = (uint8_t)n;
    memcpy(e + FILE_NAME, name, n);
    /* 短名替换长名时抹掉旧后缀，否则下次挂载会发现非零填充。 */
    memset(e + FILE_NAME + n, 0, NAME - n);
}

/**
 * @brief 改名时只改源文件项。两个名字都已校验，所有可能失败的检查都在写入前完成。
 * @param old_name 内核中的原名。
 * @param old_n 原名字节数。
 * @param new_name 内核中的目标名称。
 * @param new_n 目标名称字节数。
 * @return 成功或原名与新名相同返回 0，缺少源文件返回 -ENOENT，目标被其他文件占用返回 -EEXIST。
 */
static int rename_file(const uint8_t *old_name, size_t old_n, const uint8_t *new_name, size_t new_n) {
    uint8_t *source = find(old_name, old_n);
    if (!source)
        return -OSLAB_ENOENT;
    uint8_t *target = find(new_name, new_n);
    /* 源项本身也会匹配同名查询，要在报告目标冲突前单独处理。 */
    if (target == source)
        return 0;
    if (target)
        return -OSLAB_EEXIST;
    set_name(source, new_name, new_n);
    return 0;
}

/**
 * @brief 按用户 ABI 生成一条 56 字节文件信息，隐藏镜像地址和槽容量。
 * @param space 当前任务的用户地址空间。
 * @param out 用户输出区首地址，可跨页。
 * @param e 已用文件项的内核地址。
 * @return 完整写入返回 0，地址回绕返回 -EOVERFLOW，不可写返回 -EFAULT。
 */
static int copy_info(Space *space, uint64_t out, const uint8_t *e) {
    /* 指定初始化器将其余字段清零，复制短名称时不会把内核栈的旧字节交给用户。 */
    struct oslab_file_info info = {
        .name_length = e[1],
        .file_length = le32(e + FILE_LENGTH),
    };
    memcpy(info.name, e + FILE_NAME, info.name_length);
    /* 沿用用户复制的错误码。末地址回绕是 -75，页不可写是 -14。 */
    return user_copy_out(space, out, &info, sizeof(info));
}

/**
 * @brief 从起始槽向后枚举，遇到第一个已用项就返回，空槽仍占编号。
 * @param space 当前任务的用户地址空间。
 * @param cursor 从 0 开始的槽号，等于项数表示已经到末尾。
 * @param out 接收文件信息的用户地址，没有下一项时不访问。
 * @return 找到返回下次应传的槽号，到末尾返回 0，游标越界返回 -EINVAL，写出失败返回复制错误。
 */
static int64_t next_file(Space *space, size_t cursor, uint64_t out) {
    if (cursor > root.count)
        return -OSLAB_EINVAL;
    for (size_t i = cursor; i < root.count; i++) {
        uint8_t *e = entry(i);
        if (e[0] == OSLAB_MINIFS_ENTRY_STATE_USED) {
            /* 用 i + 1 越过这一项，也给“已到末尾”保留返回值 0。写出失败时调用者可用原游标重试。 */
            int rc = copy_info(space, out, e);
            return rc ? rc : (int64_t)(i + 1);
        }
    }
    return 0;
}

/**
 * @brief 解释文件系统调用参数，所有读写都以完整文件为单位。
 * @param f 当前任务的陷阱帧。a7 是调用号，a0、a1 通常给名称地址和字节数，a2、a3 随调用解释。
 * @return 读返回实际字节数，枚举返回下一槽号或 0，其余成功返回 0。失败返回负错误码。
 */
int64_t minifs_syscall(struct trap_frame *f) {
    Space *space = task_current_space();
    if (!space)
        return -OSLAB_EFAULT;
    if (!root.image)
        return -OSLAB_ENOENT;
    /* 枚举使用槽号和结果地址，无需把 a0 当作名称指针读取。 */
    if (f->x[17] == OSLAB_SYS_FILE_NEXT)
        return next_file(space, f->x[10], f->x[11]);

    size_t n = f->x[11];
    uint8_t name[NAME];
    int rc = copy_name(space, f->x[10], n, name);
    if (rc)
        return rc;
    /* 改名时 a2、a3 指定第二个名称。两个名字都合法后再检查源文件是否存在。 */
    if (f->x[17] == OSLAB_SYS_FILE_RENAME) {
        uint8_t new_name[NAME];
        size_t new_n = f->x[13];
        rc = copy_name(space, f->x[12], new_n, new_name);
        return rc ? rc : rename_file(name, n, new_name, new_n);
    }

    uint8_t *e = find(name, n);
    if (f->x[17] == OSLAB_SYS_FILE_CREATE) {
        if (e)
            return -OSLAB_EEXIST;
        /* 大文件也有自己的槽。即使空着，也只能挑容量与头中 slot_size 相同的槽。 */
        for (size_t i = 0; i < root.count; i++) {
            e = entry(i);
            if (e[0] == OSLAB_MINIFS_ENTRY_STATE_FREE && le32(e + SLOT_CAPACITY) == root.ordinary) {
                /* 空项的文件长度已是 0，写入状态和名称即可。原有槽内容不会作为新文件数据读出。 */
                e[0] = OSLAB_MINIFS_ENTRY_STATE_USED;
                set_name(e, name, n);
                return 0;
            }
        }
        return -OSLAB_ENOSPC;
    }
    if (!e)
        return -OSLAB_ENOENT;
    /* 查询信息只需目录项，a2 指向输出记录，不必访问数据槽。 */
    if (f->x[17] == OSLAB_SYS_FILE_STAT)
        return copy_info(space, f->x[12], e);

    uint8_t *contents = root.image + le32(e + SLOT_OFFSET);
    size_t length = le32(e + FILE_LENGTH), extent = f->x[13];
    switch (f->x[17]) {
    case OSLAB_SYS_FILE_DELETE:
        /* 保留槽的位置和容量。重新创建同名文件时，初始长度是 0。 */
        memset(e, 0, SLOT_OFFSET);
        return 0;
    /* 读时 a3 是目的容量。只写入实际文件长度，读空文件时不访问 a2。 */
    case OSLAB_SYS_FILE_READ:
        if (extent < length)
            return -OSLAB_EMSGSIZE;
        rc = user_copy_out(space, f->x[12], contents, length);
        return rc ? rc : (int64_t)length;
    /* 写时 a3 是新长度。允许写 0 字节截短文件，不能借用相邻槽的空间。 */
    case OSLAB_SYS_FILE_WRITE:
        if (extent > le32(e + SLOT_CAPACITY))
            return -OSLAB_EFBIG;
        /* 如果后一页不能读，文件的前半段也要保持原样。先检查全部源页，再动手复制。 */
        rc = user_validate(space, f->x[12], extent, false);
        if (rc)
            return rc;
        /* 验证与复制之间没有调度点。若映射此时改变，说明内核破坏了此前的保证。 */
        if (user_copy_in(space, contents, f->x[12], extent))
            kernel_fail("写文件时源页面的映射发生了变化");
        /* 复制完毕才改长度。短文件覆盖长文件时，从此只能读到新的末尾。 */
        put32(e + FILE_LENGTH, (uint32_t)extent);
        return 0;
    default:
        return -OSLAB_ENOSYS;
    }
}

/** @brief 链接脚本给出的课程镜像起点与实际内容结束后的第一个地址，两者之差即镜像字节数。 */
extern uint8_t __ramdisk_start[], __ramdisk_used_end[];

/**
 * @brief 挂载课程提供的可写镜像。只取实际装入的字节，格式错误时停止内核启动。
 */
void services_mount_course(void) {
    /* 链接脚本还预留了空白容量，把它算进去会与镜像头中的总长度矛盾。 */
    if (oslab_minifs_mount(__ramdisk_start, (size_t)(__ramdisk_used_end - __ramdisk_start)))
        kernel_fail("无法挂载课程提供的 MiniFS 镜像");
}
