//! 页池里每张页占一格。None 表示空闲，Some 记下谁可以使用或归还这张页。

use crate::runtime::KernelCell;

/// 普通页池的起始物理地址，池内第 0 页从这里开始。
pub const FIRST: usize = 0x8602_3000;
/// 页池的物理地址上界，最后一页从 `END - PAGE_SIZE` 开始。
pub const END: usize = 0x9000_0000;
/// 本内核的分配和映射单位，按字节计。4 KiB 对应 12 位页内偏移。
pub const PAGE_SIZE: usize = 4096;
/// 物理区间 `FIRST..END` 包含的整页数，也是归属表的长度。
pub const PAGE_COUNT: usize = (END - FIRST) / PAGE_SIZE;

/// 一张已分配物理页的归属。归还和移交都要比对，空闲另用 `None` 表示。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Owner {
    /// 分给内核接口调用者的普通页，可由它释放或交给用户空间。
    Kernel,
    /// 用来存放 Sv39 表项的页，查表时据此核实下级指针。
    PageTable,
    /// 用户数据页。携带所属空间的根页号，两个仍存活的空间不会共用同一编号。
    User(u32),
}

/// 页池拒绝请求的原因。合法分配请求遇到空闲页不足时单独返回 `Ok(None)`。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 传入的物理地址没有指向页首。
    Unaligned,
    /// 页首物理地址在普通页池的范围之外。
    OutsideInventory,
    /// 当前归属与预期不符，或该类页不能借给请求方。
    NotOwned,
}

/// 全局页池的管理记录。这里存放每张页的状态，实际数据仍在对应的物理页中。
struct Pool {
    /// 下标 i 对应 `FIRST + i * PAGE_SIZE`。空闲时为 `None`，分配后记下唯一持有者。
    owners: [Option<Owner>; PAGE_COUNT],
    /// 下一次从哪个下标开始搜索。这里可能仍有占用页，需要查表确认。
    next: usize,
}

/// 开机时所有页空闲。每次用 `with` 独占操作归属表，借用期间不可再进入页池。
static POOL: KernelCell<Pool> = KernelCell::new(Pool {
    owners: [None; PAGE_COUNT],
    next: 0,
});

/// 把物理页首 `pa` 转成从零开始的池内下标。
/// 未对齐返回 `Unaligned`，超出页池返回 `OutsideInventory`，两种情况都不访问归属表。
fn index(pa: usize) -> Result<usize, Error> {
    // 先校验再做无符号减法，避免低于 FIRST 的地址回绕成很大的下标。
    if pa % PAGE_SIZE != 0 {
        return Err(Error::Unaligned);
    }
    if !(FIRST..END).contains(&pa) {
        return Err(Error::OutsideInventory);
    }
    Ok((pa - FIRST) / PAGE_SIZE)
}

/// 沿用 `pages::map_pool` 建立的常驻映射。取到地址后还要查页归谁。
/// `pa` 是按页对齐的物理地址，合法时返回高半区的页首指针，越界或未对齐返回空指针。
/// 归还这张页以后，即使映射仍在也不能继续使用旧指针。
pub fn kernel_ptr(pa: u64) -> *mut u8 {
    let pa = pa as usize;
    if index(pa).is_err() {
        return core::ptr::null_mut();
    }
    // 启动时已经把整池映射到高半区。这里加固定偏移，不需要临时切换当前根。
    (pa + 0xffff_ffbf_8000_0000) as *mut u8
}

/// 给 `owner` 分配一张清零的页，成功返回 `Ok(Some(页首物理地址))`。
/// 最多找一圈。全部用完时返回 `Ok(None)`，输出物理地址的责任留给外层的 C 接口。
pub fn allocate(owner: Owner) -> Result<Option<usize>, Error> {
    POOL.with(|pool| {
        // 游标按页池总数取模，每个候选起点最多试一次。
        for _ in 0..PAGE_COUNT {
            let i = pool.next;
            pool.next = (i + 1) % PAGE_COUNT;
            if pool.owners[i].is_some() {
                continue;
            }

            let pa = FIRST + i * PAGE_SIZE;
            pool.owners[i] = Some(owner);
            // 所有根共享高半区的 S 态映射。这张页刚分给我们，还没有别人在使用。
            unsafe { kernel_ptr(pa as u64).write_bytes(0, PAGE_SIZE) };
            return Ok(Some(pa));
        }
        Ok(None)
    })
}

/// 归还页首物理地址为 `pa` 的一页，须由 `owner` 持有且已经停止使用。
/// 成功返回 `Ok(())`，下一次分配先试刚归还的这一页。地址或归属错误时返回错误，保留原记录。
pub fn release(pa: usize, owner: Owner) -> Result<(), Error> {
    let i = index(pa)?;
    POOL.with(|pool| {
        if pool.owners[i] != Some(owner) {
            return Err(Error::NotOwned);
        }
        // 这里只清归属，页里的旧内容留到下一次分配时再清零。
        pool.owners[i] = None;
        pool.next = i;
        Ok(())
    })
}

/// 检查整段用户地址时只查归属，不需要先借走页面。
/// 物理页首 `pa` 合法且当前登记为 `owner` 时返回 `Ok(())`，否则返回地址或归属错误。
/// 这只反映检查的时刻，调用者仍须保证后续使用期间页不会换主。
pub fn check_owner(pa: usize, owner: Owner) -> Result<(), Error> {
    let i = index(pa)?;
    POOL.with(|pool| {
        // 比较完整的 Owner，包含用户页所属的根页号。
        if pool.owners[i] != Some(owner) {
            return Err(Error::NotOwned);
        }
        Ok(())
    })
}

/// 只借出页表页或用户页。闭包返回前不再进页池、不切换任务。
/// 核对页首物理地址 `pa` 与 `owner`，把整页的独占字节数组交给 `action` 处理一次。
/// 成功返回闭包给出的 `T`。地址或归属检查失败时不调用闭包，返回相应错误。
/// 闭包不能把借到的引用带出函数，也不能再调用会借用同一页池的操作。
pub fn with_owned<T>(
    pa: usize,
    owner: Owner,
    action: impl FnOnce(&mut [u8; PAGE_SIZE]) -> T,
) -> Result<T, Error> {
    let i = index(pa)?;
    POOL.with(|pool| {
        // 调用者持有的普通页可能正通过裸指针使用，不能再借出第二个可变引用。
        if !matches!(owner, Owner::PageTable | Owner::User(_)) || pool.owners[i] != Some(owner) {
            return Err(Error::NotOwned);
        }
        // KernelCell 保证这期间不能再从同一张表借出物理页。
        let page = kernel_ptr(pa as u64).cast::<[u8; PAGE_SIZE]>();
        Ok(action(unsafe { &mut *page }))
    })
}

/// 只改归属。若先归还再分配，清零时就会抹掉刚写入的指令。
/// 物理页首 `pa` 确实归 `from` 时改记为 `to`，成功返回 `Ok(())`。
/// 地址错误或归属不符时返回错误，保留原记录。
pub(crate) fn transfer(pa: usize, from: Owner, to: Owner) -> Result<(), Error> {
    let i = index(pa)?;
    POOL.with(|pool| {
        // 先核对旧记录，防止从空闲页或别的空间直接取得所有权。
        if pool.owners[i] != Some(from) {
            return Err(Error::NotOwned);
        }
        pool.owners[i] = Some(to);
        Ok(())
    })
}

/// 为接口调用者申请一个零页。成功将页首物理地址写入 `out` 并返回 0。
/// 空指针返回 -22，无空闲页返回 -12，分配器内部错误返回 -5。
///
/// # Safety
/// 非空的 out 必须可写入一个对齐的 u64。失败时保留原值。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_page_alloc(out: *mut u64) -> i32 {
    if out.is_null() {
        return -22;
    }
    match allocate(Owner::Kernel) {
        Ok(Some(pa)) => {
            // 到这里才写输出，空闲页耗尽时调用者仍能看到原值。
            unsafe { out.write(pa as u64) };
            0
        }
        Ok(None) => -12,
        Err(_) => -5,
    }
}

/// 归还调用者持有的普通页。传入页首物理地址 `pa`，成功返回 0，之后不可再访问。
/// 地址错误、重复归还或仍属于某个空间时返回 -22。已映射的页需要先撤销映射。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_page_free(pa: u64) -> i32 {
    // 公开调用只可归还内核持有的普通页。把内部归属错误转换为接口约定的 -22。
    release(pa as usize, Owner::Kernel).map_or(-22, |_| 0)
}
