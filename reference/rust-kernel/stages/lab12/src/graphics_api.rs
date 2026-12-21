//! GPU 和键盘通过同一张回调表向本内核申请 DMA 内存。
//!
//! 驱动可以复制租约描述符。释放后，页和 Vec 的槽位都可以重用，
//! 因此向外只给本次分配的编号。查找时不解引用传回来的 cookie。
use crate::{dma, runtime::KernelCell};
use crate::lab_api::{OslabVgpuDmaOps as Ops, OslabVgpuLease as Lease};
use alloc::vec::Vec;
use core::{ffi::c_void, ptr};

/// 显卡和键盘共用的在用租约表。驱动只持有副本，归属和使用状态始终以内核记录为准。
struct Table {
    /// 从 1 开始的下一个令牌。回绕到 0 时停止发放，避免旧副本误指新分配。
    next: usize,
    /// 一项对应一次未释放的分配，保存编号与真正持有物理页的租约。表内位置可以变动。
    live: Vec<(usize, dma::Lease)>,
}

/// 单核内核保存的唯一租约表。表本身的地址固定，内部数组在扩容时可以搬迁。
static TABLE: KernelCell<Table> = KernelCell::new(Table {
    next: 1,
    live: Vec::new(),
});

/// 返回用于识别本表的上下文地址。驱动原样交回它即可，无需解引用。
fn owner() -> *mut c_void {
    // 取静态表自身的地址，不取内部 Vec 的数据指针，扩容不会改变它。
    (&raw const TABLE).cast_mut().cast()
}

impl Table {
    /// 把驱动传回的 `view` 与在用记录逐项比较，返回此刻的下标。
    /// 外来、已释放或任一字段被改动的副本返回 `None`。移除记录后不能再用旧下标。
    fn locate(&self, view: &Lease) -> Option<usize> {
        if view.owner != owner() {
            return None;
        }
        // 只沿内核的记录查找。cookie 仅携带编号，不能按指针去读取内容。
        self.live.iter().position(|(id, lease)| {
            *id == view.cookie.addr()
                && lease.cpu_base().cast() == view.cpu
                && lease.physical_base() == view.gpa
                && lease.requested_size() == view.bytes
        })
    }
}

/// 确认 `ctx` 来自本表后，在独占借用期间执行一次 `f` 并返回其结果。
/// 来源不符时不调用闭包，直接返回 `None`。访问期间不调度，不重入回调。
fn with_table<R>(ctx: *mut c_void, f: impl FnOnce(&mut Table) -> Option<R>) -> Option<R> {
    // 先核对调用者，借用只在下方的闭包调用期间存活。
    if ctx != owner() {
        return None;
    }
    TABLE.with(f)
}

/// 从 `ctx` 对应的表中申请 `bytes` 个有效字节，物理地址按 `alignment` 字节对齐。
/// 长度须非零，对齐至少一页。仅成功时写出 `out` 并返回 `true`。
/// 失败可能是无合适的连续页，也可能是保存租约的表无法扩容。
///
/// # Safety
/// 非空 `out` 必须对齐且能写入一份完整租约。调用期间独占驱动。
unsafe extern "C" fn allocate(
    ctx: *mut c_void,
    bytes: usize,
    alignment: usize,
    out: *mut Lease,
) -> bool {
    if out.is_null() {
        return false;
    }
    with_table(ctx, |table| {
        if table.next == 0 {
            return None;
        }
        // 先给新记录留好位置，免得取到了连续页，却没有地方记下租约。
        table.live.try_reserve(1).ok()?;
        let lease = dma::Lease::allocate(bytes, alignment)?;
        let id = table.next;
        // 给驱动两种地址。CPU 写内存用高地址，设备描述符要填物理地址。
        let view = Lease {
            owner: ctx,
            cookie: ptr::without_provenance_mut(id),
            cpu: lease.cpu_base().cast(),
            bytes,
            gpa: lease.physical_base(),
        };
        table.next = id.wrapping_add(1);
        // 登记成功后才写输出。编号递增，即使页被复用也能认出过期句柄。
        table.live.push((id, lease));
        unsafe { ptr::write(out, view) };
        Some(true)
    })
    .unwrap_or(false)
}

/// 核对 `ctx` 和 `handle`，对整段页面进行固定。过期、重复固定或空句柄返回 `false`。
///
/// # Safety
/// 非空句柄需对齐、可读且已初始化。固定只阻止页被回收。驱动仍须逐个跟踪在途请求，
/// 不得覆盖设备还在使用的槽，其他空槽可以继续填入新请求。
unsafe extern "C" fn pin(ctx: *mut c_void, handle: *mut Lease) -> bool {
    with_table(ctx, |table| {
        let i = table.locate(unsafe { handle.as_ref()? })?;
        // 从内核记录检查当前状态，不能只根据驱动手里的副本判断。
        Some(table.live[i].1.pin_for_device())
    })
    .unwrap_or(false)
}

/// 解除 `ctx` 名下 `handle` 的固定，允许后续归还。无效副本不影响其他租约。
///
/// # Safety
/// 非空句柄须对齐且可读。要确认整段都不再有设备访问。请求从未提交时可回滚，
/// 否则应等相关请求全部完成或确认复位。超时不能证明设备停止访问。
unsafe extern "C" fn unpin(ctx: *mut c_void, handle: *mut Lease) {
    with_table(ctx, |table| {
        let i = table.locate(unsafe { handle.as_ref()? })?;
        // 只能解除自己的固定。完成一条请求时，同页的其他槽可能仍然在用。
        unsafe { table.live[i].1.device_access_completed() };
        Some(())
    });
}

/// 在 `ctx` 中找到 `handle`，从起点偏移 `offset` 字节查询连续的 `bytes` 字节。
/// 区间须非空且完全落在申请长度内。成功才把来宾物理地址写入 `out` 并返回 `true`。
///
/// # Safety
/// 非空句柄须对齐且可读。非空输出位置须能独占写入一个对齐的 `u64`。
unsafe extern "C" fn gpa(
    ctx: *mut c_void,
    handle: *const Lease,
    offset: usize,
    bytes: usize,
    out: *mut u64,
) -> bool {
    if out.is_null() {
        return false;
    }
    let address = with_table(ctx, |table| {
        let i = table.locate(unsafe { handle.as_ref()? })?;
        table.live[i].1.address_for(offset, bytes)
    });
    // 先把整个区间查完。失败时连一个字节也不写到输出位置。
    let Some(address) = address else {
        return false;
    };
    unsafe { ptr::write(out, address) };
    true
}

/// 把 `ctx` 中 `handle` 对应的物理页还给页池。成功清空这个副本并返回 `true`。
/// 设备仍在使用、句柄无效或归还失败时返回 `false`，记录不变。
///
/// # Safety
/// 非空句柄须对齐、已初始化且可读写。归还后不能再沿用指向这段缓冲区的指针。
unsafe extern "C" fn release(ctx: *mut c_void, handle: *mut Lease) -> bool {
    with_table(ctx, |table| {
        let i = table.locate(unsafe { handle.as_ref()? })?;
        if !table.live[i].1.checked_release() {
            return Some(false);
        }
        // 真正归还以后才删除记录。即使外面还留有副本，locate 也找不到旧编号了。
        table.live.swap_remove(i);
        unsafe { ptr::write_bytes(handle, 0, 1) };
        Some(true)
    })
    .unwrap_or(false)
}

/// 驱动轮询时做一次短暂停顿。这里只需统一签名中的占位参数，无需操作租约表。
///
/// # Safety
/// 驱动仍持有队列，调用期间不得切换到另一个会重入此驱动的任务。
unsafe extern "C" fn yield_now(_: *mut c_void) {
    // 暂停对状态寄存器的紧密轮询，不把控制权交给调度器。
    core::hint::spin_loop();
}

/// 按驱动约定排列的六个回调。函数地址和上下文在整个开机期间都有效。
static OPS: Ops = Ops {
    allocate,
    pin,
    unpin,
    gpa,
    release,
    yield_now,
};

/// 把所有者地址写入 `context` 并返回共享操作表。输出指针为空时直接返回空指针。
///
/// # Safety
/// 非空 `context` 必须对齐且能写入一个指针。驱动每次回调都要原样传回该值。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_dma_ops(context: *mut *mut c_void) -> *const Ops {
    if context.is_null() {
        return ptr::null();
    }
    // 传出的是静态表的标识，不能给驱动一个可能因数组扩容而失效的元素地址。
    unsafe { context.write(owner()) };
    &OPS
}

/// 从已映射的窗口中借用第一块显卡的寄存器首地址。无设备时返回空指针。
/// 驱动按 32 位寄存器访问，窗口在内核中保持映射。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_gpu_mmio() -> *mut u32 {
    // 16 是显卡的设备号。此处只取第一个匹配窗口。
    crate::devices::matching(16)
        .next()
        .map_or(ptr::null_mut(), |address| address as *mut u32)
}
