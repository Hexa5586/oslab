//! 给每个空间一张根页表。先跟着 walk 找到一张页，再读 unmap_user_page，看怎样原路回去。
//!
//! 一张表有 512 项，每项 8 字节，正好占一张 4 KiB 页。虚拟地址的低 39 位按
//! 9、9、9、12 位分成四段，依次选根表项、中间项、叶项和页内字节。
//! 例如 `0x20ffe` 的三级下标为 0、0、32，偏移为 `0xffe`。再往后两个字节
//! 就到了下一张虚拟页，须重新查表，物理地址未必也只相差两个字节。

use crate::physical_pages::{self as pages, Owner};
use alloc::boxed::Box;
use core::arch::asm;

unsafe extern "C" {
    /// 链接脚本标出的启动根页表高地址。取地址后按 RV64 的 8 字节表项读取。
    static __boot_page_tables_start: u8;
}

/// 有效位。为零时查表在此结束，该虚拟地址没有映射。
const V: usize = 1;
/// 读权限。读取用户数据还要核对 U 位。
const R: usize = 2;
/// 写权限。Sv39 要求可写页同时可读。
const W: usize = 4;
/// 执行权限，决定是否允许从这张页取指。
const X: usize = 8;
/// 用户访问位。S 态时钟和串口映射把它留为零。
const U: usize = 16;
/// 访问位。建立叶项时预置，本内核不跟踪首次访问。
const A: usize = 64;
/// 脏位。对可写页预置，不再追踪哪些页发生过写入。
const D: usize = 128;
/// 读写执行位的掩码。合法有效项中三位全零表示下级指针，否则表示叶项。
const LEAF: usize = R | W | X;
/// 物理页号占 44 位。在 satp 中从位 0 开始，在页表项中从位 10 开始。
const PPN: usize = (1usize << 44) - 1;

/// 用户虚拟地址下界，包含此地址。低于它的地址（包括空指针）不能用来建用户页。
pub(crate) const USER_START: usize = 0x10000;
/// 给时钟和串口保留的两张页。每个空间都按原地址映射，只准 S 态使用。
pub(crate) const DEVICE_PAGES: [usize; 2] = [
    crate::platform::RTC_BASE as usize,
    crate::platform::UART0_BASE as usize,
];
/// 用户虚拟地址上界，不包含此地址。非空区间的最后一个字节必须比它小。
pub(crate) const USER_END: usize = 0x3fff_ff0000;

/// 建表、查表和销毁时的错误。接口层再按具体操作将其转换为负错误码。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 地址越界、页首未对齐、区间回绕，或一页装不下传入的数据。
    InvalidAddress,
    /// 物理页没有登记在目标根页号名下，不能用它建立用户映射。
    WrongOwner,
    /// 目标已有叶项，可能是已有用户页，也可能是预留的 S 态设备页。
    AlreadyMapped,
    /// 撤销时没有对应的用户叶项。没有 U 位的设备页也按此处理。
    NotMapped,
    /// 查到的页不归页表使用，或表项结构违反本内核只建 4 KiB 页的约定。
    ForeignTable,
    /// 页池中已没有可分配的页，可能缺数据页，也可能缺下级页表。
    NoPage,
    /// 保留物理页池在分配、借页或归还时报告的具体错误。
    Allocator(pages::Error),
    /// 本 hart 仍在使用待销毁的根，须先切走，才能释放它。
    ActiveRoot,
}

/// 只保存 R、W、X。是否可供 U 态访问另查 U 位。
/// 内层 `u8` 已经使用硬件位号，可以和 V、U 等标志直接组合。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Permissions(u8);

impl Permissions {
    /// 接口用低三位表示 R、W、X。PTE 的第 0 位给了 V，三位权限要左移一位。
    /// `bits` 是接口权限，位 3 必须为 U。含未知位、缺 U、无访问权限或可写不可读时
    /// 返回 `None`。成功返回按硬件位号排布的权限，U 位由建立用户叶项时补上。
    pub(crate) fn from_flags(bits: u64) -> Option<Self> {
        // 先取接口的低三位。其余位中只允许表示用户访问的位 3。
        let access = bits & 7;
        if bits & !15 != 0 || bits & 8 == 0 || access == 0 {
            return None;
        }
        // Sv39 不接受可写却不可读的叶项。
        if access & 2 != 0 && access & 1 == 0 {
            return None;
        }
        Some(Self((access << 1) as u8))
    }
    /// 只允许读取，例如只读数据段。
    pub const READ: Self = Self(R as u8);
    /// 允许读取和写入，用于用户栈、堆和可写数据段。
    pub const READ_WRITE: Self = Self((R | W) as u8);
    /// 允许读取和取指，给用户代码段使用，不授予写权限。
    pub const READ_EXECUTE: Self = Self((R | X) as u8);

    /// 取出 `self` 中已按硬件位号排布的 R、W、X，返回值不含 V 和 U。
    pub const fn bits(self) -> u8 {
        // 接口权限放在低三位，此处只取出它们，写入硬件表项时才移动位号。
        self.0
    }
}

/// 查询单个虚拟字节得到的翻译快照。修改映射后要重新查询，结果本身不持有物理页。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Translation {
    /// 对应字节的物理地址，已经带上原虚拟地址的页内偏移。
    pub physical: usize,
    /// 叶项里的读、写、执行权限，使用页表的位号。
    pub permissions: Permissions,
    /// 叶项是否置 U。查到设备页时这里是 false，调用者必须据此拒绝用户访问。
    pub user: bool,
}

/// 查表时只读 pte 就能继续向下。要回头改这一项，还得留下表地址和下标。
#[derive(Clone, Copy, Default)]
struct PathEntry {
    /// 本项所在页表的物理页首，用来找回表所在的那一页。
    table: usize,
    /// 该项在表内的下标，取值为 0 到 511。
    slot: usize,
    /// 读取时的完整表项。清零后还可以据此取回原来指向的页。
    pte: usize,
}

/// 以根页表的物理页首地址区分各个空间。
pub struct Space {
    /// 这个空间独占的根页表物理地址，装入 satp 时须换成页号。
    pub(crate) root: usize,
    /// 为 true 时由任务负责回收，外部借到句柄也不能自行销毁。
    pub(crate) task_owned: bool,
    /// 当前用户堆边界。尚未初始化时为 `None`，调整堆尾时暂时取出。
    pub(crate) heap: Option<crate::user_brk::UserHeap>,
}

/// 跳过 12 位页内偏移。第 0、1、2 级各取 9 位。
/// 从虚拟地址 `va` 取出 `level` 对应的表内下标，结果在 0 到 511 之间。
/// 传 2 查根表，1 查中间表，0 查叶项所在表。
pub(crate) fn vpn(va: usize, level: usize) -> usize {
    // 去掉 12 位页内偏移，再为每个更低的层级跳过九位。掩码 511 只保留本级下标。
    (va >> (12 + level * 9)) & 511
}

/// 物理页号在 PTE 中从第 10 位开始，在物理地址中从第 12 位开始。
/// 由本内核生成的 `pte` 取出物理页首。结果既可以指向下级表，也可以指向数据页。
pub(crate) fn table_physical(pte: usize) -> usize {
    // 去掉低十位标志，再给物理页号补回 12 位零，得到页首。
    (pte >> 10) << 12
}

/// 将对齐的物理地址 `pa` 编码成只置 V 的有效项。
/// 它能直接指向下一级表，加上访问权限后也可作为叶项使用。
pub(crate) fn pointer(pa: usize) -> usize {
    // 非叶项用第 10 位起的位段保存物理页号，最低位 V 让这条路径有效。
    (pa >> 12 << 10) | V
}

/// 判断 `va` 能否作为用户虚拟页首。须落在用户区内并且对齐，是否已被占用另查页表。
fn valid_user_page(va: usize) -> bool {
    // 范围不含 USER_END，另查余数才能排除落在页面中间的地址。
    (USER_START..USER_END).contains(&va) && va % pages::PAGE_SIZE == 0
}

/// 页首已按 4096 字节对齐。按 usize 寻址，读写一次就能取得或替换整个表项。
/// 返回页表 `page` 中第 `slot` 项的裸指针，只在借用这张页期间使用。
/// 调用处始终传入对齐的页表页，超出 512 项的下标会触发断言。
fn entry(page: &mut [u8; pages::PAGE_SIZE], slot: usize) -> *mut usize {
    assert!(slot < 512);
    // 每张表有 512 个 RV64 表项，转换成 usize 指针后再以表项为单位移动。
    page.as_mut_ptr().cast::<usize>().wrapping_add(slot)
}

/// 读取物理页表 `table` 的第 `slot` 项。下标须小于 512。
/// 成功返回整个表项，地址不合法或页的归属不对时返回 `ForeignTable`。
fn read(table: usize, slot: usize) -> Result<usize, Error> {
    // 页池先核对页首和归属。这里在独占借用期间用一次对齐的读取得整个表项。
    pages::with_owned(table, Owner::PageTable, |page| unsafe {
        entry(page, slot).read_volatile()
    })
    .map_err(|_| Error::ForeignTable)
}

/// 将完整的 `value` 写入物理页表 `table` 的第 `slot` 项，下标须小于 512。
/// 成功返回 `Ok(())`，地址或归属不符返回 `ForeignTable`。调用者负责同步地址翻译。
fn write(table: usize, slot: usize, value: usize) -> Result<(), Error> {
    // 只在闭包借到这一页时写入。传零时也是一次整项写入。
    pages::with_owned(table, Owner::PageTable, |page| unsafe {
        entry(page, slot).write_volatile(value);
    })
    .map_err(|_| Error::ForeignTable)
}

/// 检查物理页表 `table` 的 512 项是否全部为零。
/// 全部为零返回 `Ok(true)`，有非零项返回 `Ok(false)`，无法借到表页返回 `ForeignTable`。
fn empty(table: usize) -> Result<bool, Error> {
    pages::with_owned(table, Owner::PageTable, |page| {
        // 看到首个非零项就停，防止把旁边还有映射的页表释放。
        (0..512).all(|slot| unsafe { entry(page, slot).read_volatile() == 0 })
    })
    .map_err(|_| Error::ForeignTable)
}

/// 取一张归属为页表的零页。成功返回页首物理地址，无可用页返回 `NoPage`，
/// 其余错误保留在 `Allocator` 中。初始 512 项都无效。
fn alloc_table() -> Result<usize, Error> {
    // 分清页池报告的错误和搜索结束后没有空闲页这两种情况。
    pages::allocate(Owner::PageTable)
        .map_err(Error::Allocator)?
        .ok_or(Error::NoPage)
}

/// 归还已从地址翻译路径断开的物理表页 `table`。
/// 成功返回 `Ok(())`，地址或归属不合法返回包含页池错误的 `Allocator`。
fn free_table(table: usize) -> Result<(), Error> {
    // 传入页表专用的所有者，防止清理路径误收一张普通用户页。
    pages::release(table, Owner::PageTable).map_err(Error::Allocator)
}

/// 换根时刷新本 hart 的地址翻译。根不变时，修改映射的函数负责同步。
/// `next` 是完整的 satp 寄存器值，包含分页模式和根页号。返回时已使用这个根。
///
/// # Safety
/// 切换以后，当前代码、栈和即将使用的内核数据仍然可达。
pub(crate) unsafe fn activate_satp(next: usize) {
    let current: usize;
    // 先比较再切换。写 satp 后必须显式同步，否则可能继续用到旧的翻译。
    unsafe { asm!("csrr {}, satp", out(reg) current, options(nostack)) };
    if current != next {
        unsafe { asm!("csrw satp, {}", "sfence.vma zero, zero", in(reg) next, options(nostack)) };
    }
}

/// 回到启动页表。链接符号是高地址，先减去内核直映偏移再取物理页号。
///
/// # Safety
/// 调用者的代码、栈和数据都必须在启动页表中可达。
pub(crate) unsafe fn activate_boot() {
    // 启动根是链接符号，指针指向高半区。satp 接收物理页号，模式字段 8 表示 Sv39。
    let root = (&raw const __boot_page_tables_start as usize).wrapping_sub(0xffff_ffbf_8000_0000);
    unsafe { activate_satp((8usize << 60) | (root >> 12)) };
}

impl Space {
    /// 根页最后一个归还。两个仍在使用的空间不会有相同的根页号。
    /// 用 `self` 的根页号构造用户页的归属标识，供分配、检查、移交和回收时比对。
    pub(crate) fn owner(&self) -> Owner {
        // 同一虚拟地址可存在于不同空间。根页号区分这些空间各自持有的数据页。
        Owner::User((self.root / pages::PAGE_SIZE) as u32)
    }

    /// 先建私有根，接好 S 态所需的映射，全部成功以后才把空间交给调用者。
    /// `heap` 为 `Some` 时一并记录初始堆边界并把销毁权交给任务。传 `None` 可创建普通空间。
    /// 成功返回拥有空间的 `Box`，尚未切换根。建表中途失败会先回收已接好的私有页。
    pub(crate) fn new(heap: Option<crate::user_brk::UserHeap>) -> Result<Box<Self>, Error> {
        let mut space = Box::new(Self {
            root: alloc_table()?,
            task_owned: heap.is_some(),
            heap,
        });
        // 闭包内的问号会把错误交给 result，外面仍持有完整的 space，可以统一善后。
        let result = (|| {
            // 低地址只给时钟和串口留页，不置 U。启动时 RAM 的低地址映射不带过来。
            for pa in DEVICE_PAGES {
                space.map_leaf(pa, pa, R | W)?;
            }
            // 高半区与启动根共用下级表。换根以后仍能取指、用栈、访问页池。
            let boot = &raw const __boot_page_tables_start as *const usize;
            // 启动根由链接脚本保证整页对齐且长期有效，只读取它的第 256 到 259 项。
            for slot in 256..260 {
                write(space.root, slot, unsafe { boot.add(slot).read_volatile() })?;
            }
            Ok(())
        })();
        if let Err(error) = result {
            // 构造期间没有切换到新根，失败时可以立刻按私有页表回收。
            space.release_pages()?;
            return Err(error);
        }
        Ok(space)
    }

    /// 取出堆尾记录，借用整个空间修改页表，完成后放回。这样同一时刻只有一份可变借用。
    /// `requested` 是目标用户堆尾的字节地址，传 0 查询。没有堆返回 0，
    /// 否则返回调整后的堆尾，目标不合法或扩张失败时返回原堆尾。
    pub(crate) fn brk(&mut self, requested: usize) -> usize {
        // take 把原位置留成 None。即使 change 返回原堆尾，下面也要把记录放回去。
        let Some(mut heap) = self.heap.take() else {
            return 0;
        };
        let result = heap.change(self, requested);
        self.heap = Some(heap);
        result
    }

    /// 比较当前 hart 的 satp 页号与 `self` 的根页号，相同表示硬件还在用这棵树。
    fn active(&self) -> bool {
        let satp: usize;
        unsafe { asm!("csrr {}, satp", out(reg) satp, options(nostack)) };
        // 屏蔽分页模式和地址空间标识，单独比较低 44 位的物理页号。
        satp & PPN == self.root >> 12
    }

    /// 非叶项也可能发生变化。当前根立即同步，其他根等切换时同步。
    /// 修改过的叶项或上级指针都可能留在硬件的地址翻译缓存中，因此这里同步整个根。
    fn sync_if_active(&self) {
        if self.active() {
            // 两个零寄存器表示本 hart 上所有地址和地址空间都要同步。
            unsafe { asm!("sfence.vma zero, zero", options(nostack)) };
        }
    }

    /// 找到映射时交回经过的三项。无效项返回 None，结构不对则返回错误。
    /// `va` 可以带页内偏移，越界返回 `InvalidAddress`。成功时 `path[2]` 存根表项，
    /// `path[1]` 存下级指针，`path[0]` 存叶项。表页或表项不合约定返回 `ForeignTable`。
    fn walk(&self, va: usize) -> Result<Option<[PathEntry; 3]>, Error> {
        if !(USER_START..USER_END).contains(&va) {
            return Err(Error::InvalidAddress);
        }
        let mut table = self.root;
        let mut path = [PathEntry::default(); 3];
        // 从根到叶依次使用三个 9 位下标。先查 V，缺项可以立即返回而不读下级。
        for level in (0..=2).rev() {
            let slot = vpn(va, level);
            let pte = read(table, slot)?;
            if pte & V == 0 {
                return Ok(None);
            }
            // 这里只建 4 KiB 映射。经过 L2、L1 时，表项必须指向下一级。
            let invalid = if level == 0 {
                pte & LEAF == 0 || pte & W != 0 && pte & R == 0
            } else {
                pte & !((PPN << 10) | V) != 0
            };
            if invalid {
                return Err(Error::ForeignTable);
            }
            // 先保留原表和槽位，再把表项中的页号还原为下一张表的物理地址。
            path[level] = PathEntry { table, slot, pte };
            table = table_physical(pte);
        }
        Ok(Some(path))
    }

    /// 保留页内偏移。落在同一页的两个相邻字节，物理地址也相邻。
    /// 用 `self` 的根翻译用户地址范围内的 `va`。缺页返回 `Ok(None)`，越界或页表异常返回错误。
    /// 查到的 `Translation` 也可能对应设备页，使用前还要核对 `user` 和读写权限。
    pub fn lookup_user(&self, va: usize) -> Result<Option<Translation>, Error> {
        // Option::map 只在有叶项时组装结果，低 12 位偏移原样拼回物理地址。
        Ok(self.walk(va)?.map(|path| Translation {
            physical: table_physical(path[0].pte) | (va & 4095),
            permissions: Permissions((path[0].pte & LEAF) as u8),
            user: path[0].pte & U != 0,
        }))
    }

    /// 把当前空间已持有的物理页首 `pa` 映射到用户虚拟页首 `va`。
    /// `permissions` 指定读写执行位，这里补 U。成功返回 `Ok(())`，地址未对齐、归属不符、
    /// 已有映射或补表失败时返回对应错误。无论成功与否，这一层都不移交数据页。
    pub fn map_user_page(
        &mut self,
        va: usize,
        pa: usize,
        permissions: Permissions,
    ) -> Result<(), Error> {
        if !valid_user_page(va) {
            return Err(Error::InvalidAddress);
        }
        // 即使物理地址在页池内，也须防止误用别的空间的数据页或一张页表页。
        pages::check_owner(pa, self.owner()).map_err(|_| Error::WrongOwner)?;
        self.map_leaf(va, pa, permissions.bits() as usize | U)
    }

    /// 已有映射返回 AlreadyMapped。补中间表时只记下这次新建的分支。
    /// 在页对齐的虚拟地址 `va` 处安装指向物理页首 `pa` 的叶项。`bits` 是硬件权限，
    /// 调用方决定是否加 U，以便设备页沿用同一套建表过程。成功返回 `Ok(())`。
    /// 失败时撤销新接上的下级表，数据页仍由调用方处理。
    fn map_leaf(&mut self, va: usize, pa: usize, bits: usize) -> Result<(), Error> {
        if self.lookup_user(va)?.is_some() {
            return Err(Error::AlreadyMapped);
        }

        // 根已经有了，至多再建两张表。每次记下父表、下标和新表的物理地址。
        let mut made = [(0, 0, 0); 2];
        let mut count = 0;
        let mut table = self.root;
        // 把建表包在闭包里，让任何一步的问号都能回到下方的撤销分支。
        let result = (|| {
            for level in (1..=2).rev() {
                let slot = vpn(va, level);
                let old = read(table, slot)?;
                if old & V != 0 {
                    // 有效的中间项只能指向表。复用旧分支，回滚时不能释放它。
                    if old & LEAF != 0 {
                        return Err(Error::ForeignTable);
                    }
                    table = table_physical(old);
                } else {
                    let child = alloc_table()?;
                    if let Err(e) = write(table, slot, pointer(child)) {
                        // 父项尚未写成，child 还没有记录到 made 中，只能在这里单独归还。
                        free_table(child)?;
                        return Err(e);
                    }
                    made[count] = (table, slot, child);
                    count += 1;
                    table = child;
                }
            }
            write(
                table,
                vpn(va, 0),
                // 预置访问位。可写页再置脏位。
                pointer(pa) | bits | A | if bits & W != 0 { D } else { 0 },
            )
        })();
        if result.is_err() {
            // 这里能收到上面闭包里 `?` 返回的错误。按创建的相反次序退回去。
            for &(parent, slot, child) in made[..count].iter().rev() {
                // 父指针清零并同步后才能释放子表，避免旧翻译访问已重新分配的物理页。
                write(parent, slot, 0)?;
                self.sync_if_active();
                free_table(child)?;
            }
        } else {
            self.sync_if_active();
        }
        result
    }

    /// 撤下用户映射并交回数据页的物理地址。还可以拿这张页映到别处。
    /// `va` 是用户虚拟页首，返回的是仍归本空间的物理页首，外层负责移交或归还。
    /// 未对齐或越界返回 `InvalidAddress`，无对应用户页返回 `NotMapped`，内部错误继续上报。
    pub fn unmap_user_page(&mut self, va: usize) -> Result<usize, Error> {
        if !valid_user_page(va) {
            return Err(Error::InvalidAddress);
        }
        let path = self.walk(va)?.ok_or(Error::NotMapped)?;
        // 同一地址范围内还有两张 S 态设备页，不允许用户接口把它们撤下。
        if path[0].pte & U == 0 {
            return Err(Error::NotMapped);
        }
        write(path[0].table, path[0].slot, 0)?;
        self.sync_if_active();

        // 从最下层往上找。还有别人在用同一张表就停。
        for level in 0..2 {
            if !empty(path[level].table)? {
                break;
            }
            // 先清父项再释放子页。循环只处理第 0 和 1 级，根留到销毁空间时回收。
            write(path[level + 1].table, path[level + 1].slot, 0)?;
            self.sync_if_active();
            free_table(path[level].table)?;
        }
        Ok(table_physical(path[0].pte))
    }

    /// 先处理下级表，再清掉指向它的表项，最后归还下级表本身。
    /// 清空已停用空间的私有子树。传入表的物理地址 `table` 和级数 `level`（根为 2）。
    /// 成功时仅保留 `table` 本身，交给上层释放。结构或归属异常时返回错误，不恢复已经释放的页。
    fn reclaim(&self, table: usize, level: usize) -> Result<(), Error> {
        for slot in 0..512 {
            let pte = read(table, slot)?;
            if pte & V == 0 {
                continue;
            }
            let pa = table_physical(pte);
            if pte & LEAF == 0 {
                // 第 0 级已是最末级，再出现下级指针说明表的结构有误。
                if level == 0 {
                    return Err(Error::ForeignTable);
                }
                self.reclaim(pa, level - 1)?;
                write(table, slot, 0)?;
                free_table(pa)?;
            } else {
                if level != 0 {
                    return Err(Error::ForeignTable);
                }
                // 设备页不曾从页池分配，只撤销映射。
                if !DEVICE_PAGES.contains(&pa) {
                    pages::release(pa, self.owner()).map_err(Error::Allocator)?;
                }
                write(table, slot, 0)?;
            }
        }
        Ok(())
    }

    /// 销毁期间不能再通过这个根访存。成功后只剩保存 Space 的对象还要回收。
    /// 活动根直接返回 `ActiveRoot`。其余情况从 `self` 中断开共享分支，再递归回收私有部分。
    /// 成功返回 `Ok(())`，调用者随后应释放描述对象，不再查表。回收中发现的内部错误向上传递。
    pub(crate) fn release_pages(&mut self) -> Result<(), Error> {
        if self.active() {
            return Err(Error::ActiveRoot);
        }
        // 高半区的子树还要给别的根用。这里只去掉自己根表里的指针。
        for slot in 256..260 {
            write(self.root, slot, 0)?;
        }
        // 归还数据页时还要按根页号比对归属，因此根页自身最后释放。
        self.reclaim(self.root, 2)?;
        free_table(self.root)
    }

    /// 取一张清零的页，先通过高半区填入内容，最后才按指定权限映给用户。
    /// `va` 是用户虚拟页首，`flags` 给出最终权限。`source` 最多一页，剩余位置保留为零。
    /// 成功返回 `Ok(())`。初值过长、地址不合法、缺页或遇到冲突时返回错误，未装好的新页会归还。
    pub(crate) fn map_new_page(
        &mut self,
        va: usize,
        flags: Permissions,
        source: &[u8],
    ) -> Result<(), Error> {
        if source.len() > pages::PAGE_SIZE {
            return Err(Error::InvalidAddress);
        }
        let owner = self.owner();
        let pa = pages::allocate(owner)
            .map_err(Error::Allocator)?
            .ok_or(Error::NoPage)?;
        // 初始化时用内核的可写映射，之后才安装用户叶项，代码页不需要暂时开放用户写权限。
        let result = pages::with_owned(pa, owner, |page| {
            page[..source.len()].copy_from_slice(source);
        })
        .map_err(Error::Allocator)
        .and_then(|_| self.map_user_page(va, pa, flags));
        if result.is_err() {
            // 本层申请了数据页，借页失败或建表失败时都由本层归还。
            pages::release(pa, owner).map_err(Error::Allocator)?;
        }
        result
    }

    /// 整段要么都建立，要么保持原样。撤销新叶时也要归还新建的空表。
    /// 从用户虚拟页首 `va` 起建立 `count` 个连续零页，所有页使用 `flags`，物理页不必连续。
    /// 零页数直接成功。非空区间越界或未对齐返回地址错误，冲突或分配失败时保留原映射并返回错误。
    /// 这里保证一次调用结束时结果完整，依赖调用期间独占该空间。
    pub(crate) fn map_user_range_atomic(
        &mut self,
        va: usize,
        count: usize,
        flags: Permissions,
    ) -> Result<(), Error> {
        // 页数先乘页大小，再加起始地址。两步都须检查溢出，防止末端回绕。
        let end = count
            .checked_mul(4096)
            .and_then(|n| va.checked_add(n))
            .ok_or(Error::InvalidAddress)?;
        if count == 0 {
            return Ok(());
        }
        if !valid_user_page(va) || end > USER_END {
            return Err(Error::InvalidAddress);
        }

        // 先查冲突。即使最后一页已占用，也不必先分配前面的页。
        for address in (va..end).step_by(4096) {
            if self.lookup_user(address)?.is_some() {
                return Err(Error::AlreadyMapped);
            }
        }
        for address in (va..end).step_by(4096) {
            if let Err(error) = self.map_new_page(address, flags, &[]) {
                // 当前这一页交给 map_new_page 善后。我们只退还已经映射的页。
                for committed in (va..address).step_by(4096).rev() {
                    let pa = self.unmap_user_page(committed)?;
                    pages::release(pa, self.owner()).map_err(Error::Allocator)?;
                }
                return Err(error);
            }
        }
        Ok(())
    }

    /// 在本 hart 上使用当前空间的根。
    /// 返回时 satp 选中的就是 `self` 持有的物理根表，CPU 仍在 S 态运行。
    ///
    /// # Safety
    /// 在切走之前保留这个空间，确保内核代码和栈仍可访问。
    pub unsafe fn activate(&self) {
        // MODE 字段写 8，地址空间标识为 0，物理页首去掉低 12 位后才是页号。
        unsafe { activate_satp((8usize << 60) | (self.root >> 12)) };
    }
}
