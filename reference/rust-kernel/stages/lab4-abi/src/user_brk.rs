//! 记录精确到字节的堆尾。跨过页边界时，才需要向页池申请或归还页。

use crate::{abi, elf_validate::Image, memory_api, physical_pages as pages};
use crate::sv39::{self, Permissions, Space};

/// 堆扩张和回收使用的页大小，按字节计。
const PAGE: usize = pages::PAGE_SIZE;
/// 允许的最大堆尾，等于栈下保护页的起点。堆尾指向的那个字节不属于堆。
const MAX_BREAK: usize = abi::BRK_MAXIMUM as usize;

/// 每个空间独立保存的用户堆边界。实际占用的页由对应空间的页表和物理页池记录。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct UserHeap {
    /// 堆起始的用户虚拟地址，按页对齐，收缩时不能越过此下限。
    initial: usize,
    /// 堆之后第一个字节的地址，可落在页中间。等于 initial 时用户堆为空。
    current: usize,
}

impl UserHeap {
    /// 以用户地址 `initial` 创建空堆记录，暂不分配物理页。
    /// 地址在 `USER_START..=MAX_BREAK` 且按页对齐时返回 `Some`，否则返回 `None`。
    pub(crate) fn from_start(initial: usize) -> Option<Self> {
        // 允许从保护页起点建立空堆，但这种堆没有继续向上扩张的空间。
        (initial >= sv39::USER_START && initial <= MAX_BREAK && initial % PAGE == 0).then_some(
            Self {
                initial,
                current: initial,
            },
        )
    }

    /// ELF 中的段按地址递增。最后一段占用的整页范围刚好给出堆的起点。
    /// 从已校验的 `image` 取得最后一段之后的页首，返回从这里开始的空堆记录。
    /// 没有装载段或起点不符合对齐和范围要求时返回 `None`。
    pub fn from_image(image: &Image) -> Option<Self> {
        // 装载段按地址递增。最后一段的对齐末端就是堆的候选起点，没有装载段时直接返回 None。
        Self::from_start(image.loads.last()?.page_end)
    }

    /// 回收 `space` 的整页区间 `start..end`。两端都是按页对齐的用户虚拟地址。
    /// 只由缩堆路径调用，区间中的每张页都须由本堆持有。缺页或归属错误会触发 panic。
    fn release_range(space: &mut Space, start: usize, end: usize) {
        let owner = space.owner();
        for address in (start..end).step_by(PAGE) {
            // 撤销映射会同步当前根并回收空表。数据页还归这个空间，需要单独还给页池。
            let frame = space.unmap_user_page(address).expect("堆页没有用户映射");
            pages::release(frame, owner).expect("要归还的物理页不属于本空间");
        }
    }

    /// 失败时仍返回原来的地址，不能把错误码当作新地址。
    /// 在所属的 `space` 中调整 `self` 表示的用户堆。传 `requested = 0` 查询，
    /// 否则把它当成以字节计的新堆尾。成功返回实际堆尾，越界、冲突或分配失败保留旧值。
    pub fn change(&mut self, space: &mut Space, requested: usize) -> usize {
        let old = self.current;
        if requested == 0 || requested == old {
            return old;
        }
        if requested < self.initial || requested > MAX_BREAK {
            return old;
        }

        // 堆尾仍在原来那张页里时，两个上界相等，后面只改 current。
        let old_end = old.div_ceil(PAGE) * PAGE;
        let new_end = requested.div_ceil(PAGE) * PAGE;
        if new_end > old_end {
            // 只申请新覆盖的页。中途出错时按原路撤销新增页，旧堆和旧记录都保留。
            if space
                .map_user_range_atomic(
                    old_end,
                    (new_end - old_end) / PAGE,
                    Permissions::READ_WRITE,
                )
                .is_err()
            {
                return old;
            }
        } else if new_end < old_end {
            // 从新上界开始归还，仍保留部分数据的最后一页不能释放。
            Self::release_range(space, new_end, old_end);
        }
        // 先完成页表操作，再写入调用者指定的精确字节地址。
        self.current = requested;
        requested
    }
}

/// 设置这个空间的最低堆尾。再次初始化保留原有记录。
/// 对 `handle` 指向的空间用页对齐地址 `initial` 初始化空堆，成功返回 0。
/// 空句柄或起点非法返回 -22，已有堆时返回 -17。此时不申请堆页。
///
/// # Safety
/// 非空句柄须指向有效的 Space。调用期间不能通过别处访问它。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_brk_init(
    handle: *mut core::ffi::c_void,
    initial: u64,
) -> i32 {
    unsafe {
        memory_api::apply(handle, |object| {
            // 先排除重复初始化，再验证起点。问号提前返回时不会改动旧记录。
            if object.heap.is_some() {
                return Err(-17);
            }
            object.heap = Some(UserHeap::from_start(initial as usize).ok_or(-22)?);
            Ok(())
        })
    }
}

/// 传 0 查询堆尾。没有建立堆时返回 0。
/// `handle` 指向目标空间，`requested` 为按字节指定的用户虚拟地址。
/// 成功返回实际堆尾，越界、冲突或分配失败返回原堆尾，空句柄也返回 0。
///
/// # Safety
/// 非空句柄须指向有效的 Space。调用期间不能通过别处访问它。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_space_brk(handle: *mut core::ffi::c_void, requested: u64) -> u64 {
    // 闭包直接返回地址，外层把获取句柄失败也归为没有可查询的堆。
    unsafe { memory_api::with_space_mut(handle, |object| object.brk(requested as usize) as u64) }
        .unwrap_or(0)
}
