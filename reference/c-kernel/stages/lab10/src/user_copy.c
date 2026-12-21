/** @file
 * @brief 把用户虚拟地址翻成物理地址，再用内核的常驻映射复制。无需临时切换 satp。
 */
#include "memory.h"

/**
 * @brief 逐页确认整段用户地址可访问，只查页表和归属，不读写数据。
 * @param space 解释虚拟地址的空间，可以不是当前根。
 * @param va 首字节的用户虚拟地址，可以有页内偏移。
 * @param length 字节数。为 0 时无需检查空间和地址。
 * @param to_user 为 true 要求每页有 U、W，反向读取要求 U、R。
 * @return 通过返回 0。末端回绕返回 -75，越界、缺页、权限或归属不符返回 -14。
 */
int user_validate(Space *space, uint64_t va, uint64_t length, bool to_user) {
    if (length == 0)
        return 0;
    /* end 指向最后一个字节之后。先判断加法溢出，避免回绕后误判为短区间。 */
    uint64_t end;
    if (__builtin_add_overflow(va, length, &end))
        return -75;
    if (space == NULL || va < USER_LOW || end > USER_HIGH)
        return -14;
    uint64_t required = to_user ? OSLAB_MEM_WRITE : OSLAB_MEM_READ;
    /* 首地址向下取整，逐次查到页首物理地址。end 恰好在页首时不多查一页。 */
    for (uint64_t address = va & ~UINT64_C(4095); address < end; address += PAGE_BYTES) {
        struct oslab_mapping mapping;
        if (space_lookup(space, address, &mapping) != 0 ||
            !(mapping.permissions & OSLAB_MEM_USER) || !(mapping.permissions & required) ||
            !physical_owned(mapping.physical, user_owner(space)))
            return -14;
    }
    return 0;
}

/**
 * @brief 先检查整个区间，再按用户页边界拆成若干次内核复制。
 * @param space 用户缓冲区所属的空间，复制期间须保持映射稳定。
 * @param va 用户缓冲区的起始虚拟地址。
 * @param buffer 内核一侧的连续缓冲区，按方向可读或可写，不能与用户数据重叠。
 * @param length 复制的字节数，传 0 不访问两端。
 * @param to_user 为 true 从 buffer 写向用户，为 false 从用户读到 buffer。
 * @return 成功返回 0。验证失败返回原错误，验证后翻译意外失效返回 -5。
 */
static int user_copy(Space *space, uint64_t va, void *buffer, size_t length, bool to_user) {
    /* 单 hart 上本次内核调用不让出处理器，时钟处理函数也不会改变映射。
     * 因此能把整段检查放在复制循环外，避免最后一页出错时已经改动前几页。 */
    int rc = user_validate(space, va, length, to_user);
    if (rc != 0)
        return rc;

    size_t done = 0;
    while (done < length) {
        struct oslab_mapping mapping;
        if (space_lookup(space, va + done, &mapping) != 0)
            return -5;

        /* 从 0x20ffe 开始复制四字节，第一轮只能复制两个。下一个虚拟页要重新查表。 */
        size_t offset = mapping.physical % PAGE_BYTES;
        size_t n = PAGE_BYTES - offset;
        if (n > length - done)
            n = length - done;
        /* kernel_ptr 只收物理页首。减去偏移取得高半区指针，复制时再加回偏移。 */
        uint8_t *page = kernel_ptr(mapping.physical - offset);
        uint8_t *other = (uint8_t *)buffer + done;
        if (to_user)
            memcpy(page + offset, other, n);
        else
            memcpy(other, page + offset, n);
        done += n;
    }
    return 0;
}

/**
 * @brief 按用户读权限把数据取到内核，允许跨页。
 * @param space 源地址空间。
 * @param dst 内核独占的可写区，至少容纳 length 字节，不能与源重叠。
 * @param va 源的用户虚拟地址。
 * @param length 字节数，传 0 不访问数据。
 * @return 成功返回 0。用户范围验证失败返回负错误码，保留整个目的区。
 */
int user_copy_in(Space *space, void *dst, uint64_t va, size_t length) {
    /* false 表示读用户页，目标 dst 位于内核中，权限检查落在源区间。 */
    return user_copy(space, va, dst, length, false);
}

/**
 * @brief 按用户写权限把内核数据送到用户空间。
 * @param space 目的地址空间。
 * @param va 目的用户虚拟地址。
 * @param src 内核中可读的 length 个字节，不能与目的区重叠。
 * @param length 字节数，传 0 不访问数据。
 * @return 成功返回 0。用户范围验证失败返回负错误码，不写入任何用户页。
 */
int user_copy_out(Space *space, uint64_t va, const void *src, size_t length) {
    /* 共用的入口用 void * 表示两个方向。传 true 只会读 src。 */
    return user_copy(space, va, (void *)src, length, true);
}

/**
 * @brief 检查接口参数，把内部复制结果换成有符号字节数。
 * @param handle 有效空间句柄，长度为零也需提供。
 * @param buffer 内核一侧的缓冲区，仅空复制时允许 NULL。
 * @param va 用户一侧的首字节虚拟地址。
 * @param length 字节数，上限为 INT64_MAX。
 * @param to_user 为 true 时只读 buffer，为 false 时写入 buffer。
 * @return 成功返回 length。空指针不合法返回 -22，长度溢出返回 -75，其余错误来自 user_copy。
 */
static int64_t public_copy(void *handle, void *buffer, uint64_t va, uint64_t length,
                           bool to_user) {
    if (handle == NULL)
        return -22;
    if (length == 0)
        return 0;
    /* 成功值要能放进 int64_t，避免把很大的正长度当作负错误码返回。 */
    if (length > INT64_MAX)
        return -75;
    if (buffer == NULL)
        return -22;
    int rc = user_copy(handle, va, buffer, (size_t)length, to_user);
    return rc == 0 ? (int64_t)length : rc;
}

/**
 * @brief 从用户空间读出数据，整段检查通过后再写内核。
 * @param handle 源空间的非空句柄。
 * @param out 可独占写入 length 字节的内核缓冲区，不与源重叠。
 * @param va 用户起始虚拟地址，覆盖的每一页都要有 U、R。
 * @param length 字节数，为 0 时不访问 va 和 out。
 * @return 成功返回字节数。参数无效返回 -22，溢出返回 -75，用户访问不合法返回 -14。
 */
int64_t oslab_space_copy_in(void *handle, void *out, uint64_t va, uint64_t length) {
    /* 由内核接收字节，false 让公共路径按用户可读权限逐页检查。 */
    return public_copy(handle, out, va, length, false);
}

/**
 * @brief 把内核数据写给用户，末页不可写时连第一页也不动。
 * @param handle 目的空间的非空句柄。
 * @param va 用户起始虚拟地址，覆盖的每一页都要有 U、W。
 * @param source 可读 length 字节的内核缓冲区，不与目的区重叠。
 * @param length 字节数，为 0 时不访问 va 和 source。
 * @return 成功返回字节数。参数无效返回 -22，溢出返回 -75，用户访问不合法返回 -14。
 */
int64_t oslab_space_copy_out(void *handle, uint64_t va, const void *source, uint64_t length) {
    /* true 让复制沿内核到用户的方向进行。统一形参去掉了 const，实际不会写 source。 */
    return public_copy(handle, (void *)source, va, length, true);
}
