//! 先只分给调用者。引入用户页表后，再区分页表页和各个空间的数据页。

use crate::runtime::KernelCell;

/// 可分配区域的首个物理地址，对应下标 0。
const FIRST: usize = 0x8602_3000;
/// 可分配区域的物理地址上界，最后一页从 `END - PAGE_SIZE` 开始。
const END: usize = 0x9000_0000;
/// 以 4 KiB 为单位分配和归还，常量的单位是字节。
const PAGE_SIZE: usize = 4096;
/// 普通页池中能容纳的整页数，也是使用记录的长度。
const PAGE_COUNT: usize = (END - FIRST) / PAGE_SIZE;

/// 这一步只记录页是否已分配。启动时 BSS 已清零，所有页都空闲。
struct Pool {
    /// 第 i 格为真表示物理地址 `FIRST + i * PAGE_SIZE` 对应的页仍在用。
    used: [bool; PAGE_COUNT],
    /// 下一次从哪个下标开始搜索。这里可能仍有占用页，需要查表确认。
    next: usize,
}

/// 开机时所有页空闲。每次用 `with` 独占操作归属表，借用期间不可再进入页池。
static POOL: KernelCell<Pool> = KernelCell::new(Pool {
    used: [false; PAGE_COUNT],
    next: 0,
});

/// `pages::map_pool` 给每张普通页保留了 S 态专用的高地址映射。
/// `pa` 是物理页首，合法时返回高半区指针。越界或不对齐返回空指针，取得地址不代表页已分配。
pub fn kernel_ptr(pa: u64) -> *mut u8 {
    let pa = pa as usize;
    if !(FIRST..END).contains(&pa) || pa % PAGE_SIZE != 0 {
        return core::ptr::null_mut();
    }
    // 启动时已经把整池映射到高半区。这里加固定偏移，不需要临时切换当前根。
    (pa + 0xffff_ffbf_8000_0000) as *mut u8
}

/// 成功把已清零的页首物理地址写入 `physical` 并返回 0。空输出或地址转换失败返回 -22。
/// 从上次停下的地方继续。绕一圈还没找到就保留输出原值，返回 -12。
///
/// # Safety
/// 单核关中断，页池已映射。非空的 `physical` 必须指向对齐、可写的内核变量。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_page_alloc(physical: *mut u64) -> i32 {
    if physical.is_null() {
        return -22;
    }

    POOL.with(|pool| {
        // 游标按页池总数取模，每个候选起点最多试一次。
        for _ in 0..PAGE_COUNT {
            let i = pool.next;
            pool.next = (i + 1) % PAGE_COUNT;
            if pool.used[i] {
                continue;
            }

            let pa = (FIRST + i * PAGE_SIZE) as u64;
            let page = kernel_ptr(pa);
            if page.is_null() {
                return -22;
            }
            pool.used[i] = true;

            // 这张页已经归调用者，清空它，再把页首物理地址交出去。
            unsafe {
                page.write_bytes(0, PAGE_SIZE);
                physical.write(pa);
            }
            return 0;
        }
        -12
    })
}

/// 归还持有的物理页首 `pa`，成功返回 0。未对齐、越界或重复归还返回 -22。
/// 先验证页首地址，再做无符号减法。重复归还不改变记录。
///
/// # Safety
/// 单核关中断。成功归还后，调用者不能再访问这张页。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_page_free(pa: u64) -> i32 {
    let pa = pa as usize;
    if !(FIRST..END).contains(&pa) || pa % PAGE_SIZE != 0 {
        return -22;
    }
    let i = (pa - FIRST) / PAGE_SIZE;
    POOL.with(|pool| {
        // 只有已分配的页才能回到空闲状态，旧数据在下一次分配时再清零。
        if !pool.used[i] {
            return -22;
        }
        pool.used[i] = false;
        0
    })
}
