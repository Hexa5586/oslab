#![no_std]
#![cfg_attr(feature = "install-oom-handler", feature(alloc_error_handler))]
#![deny(unsafe_op_in_unsafe_fn)]

//! Rust 内核的固定堆。启动时已经准备好 16 MiB，在 `oslab_main` 里就可以分配。
//!
//! 启用 `install-global` 时，`Box` 和 `Vec` 都从这块堆取内存。
//! 想在分配失败后继续运行，可以调用 [`fallible_allocate`]，
//! 用完后把原指针和同一个 [`Layout`] 交给 [`deallocate`]。
//!
//! C 实现在 `core/heap.c`。从 `oslab_heap_alloc` 中申请 13 字节的例子，
//! 可以看出块头和对齐填充还要占用多少空间。

use core::alloc::{GlobalAlloc, Layout};
use core::fmt;
use core::ptr::NonNull;

/// 收纳与 C 头文件一致的常量和外部声明。裸指针操作集中在这个模块的调用点。
#[allow(dead_code)]
mod contract {
    include!("../bindings.rs");
}

pub use contract::{HEAP_RESERVED_BYTES, KERNEL_HEAP_DEFAULT_ALIGNMENT, KERNEL_HEAP_MAX_ALIGNMENT};

/// 将 [`GlobalAlloc`] 的请求交给同一个 C 分配器。
/// 分配器本身是零大小类型，所有实例使用同一张由 C 实现维护的空闲链表。
#[derive(Clone, Copy, Debug, Default)]
pub struct OslabGlobalAllocator;

/// 一次失败的内核分配。先看是否要求了超过一页的对齐，再核对大小。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct KernelAllocError {
    /// 请求的字节数。
    pub size: usize,
    /// `Layout` 原来要求的对齐。
    pub requested_alignment: usize,
    /// 用 16 作下限后得到的对齐值。
    pub effective_alignment: usize,
}

impl fmt::Display for KernelAllocError {
    /// 把 `self` 中的字节数、原始对齐和调整后的对齐写到 `formatter`。
    /// 写入成功返回 `Ok(())`，输出端拒绝写入时返回格式化错误。
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        // 直接写到已有的格式化目标，避免为描述一次分配失败而再申请字符串缓冲区。
        write!(
            formatter,
            "kernel allocator exhausted: size={} requested_alignment={} effective_alignment={}",
            self.size, self.requested_alignment, self.effective_alignment
        )
    }
}

impl OslabGlobalAllocator {
    /// 把 `layout` 的对齐要求换成 C 堆可用的字节对齐值。
    /// 小于 16 时提高到 16，大于 4096 时返回 `None`，其余返回 `Some(对齐值)`。
    #[inline]
    fn effective_alignment(layout: Layout) -> Option<usize> {
        // Layout 已保证对齐是 2 的幂。C 堆切块时至少需要 16 字节对齐。
        let alignment = layout.align().max(KERNEL_HEAP_DEFAULT_ALIGNMENT);
        (alignment <= KERNEL_HEAP_MAX_ALIGNMENT).then_some(alignment)
    }

    /// 用 `self` 代表的固定堆满足 `layout`。成功返回独占但尚未初始化的首地址。
    /// 零长度、对齐超过一页、堆未就绪或没有合适的空闲块时返回空指针。
    #[inline]
    fn allocate(self, layout: Layout) -> *mut u8 {
        // 不能把过大的对齐向下截断，否则调用者拿到的地址可能不满足 Layout。
        let Some(alignment) = Self::effective_alignment(layout) else {
            return core::ptr::null_mut();
        };
        // 已核对对齐。C 堆只会返回独占区域的首地址或空指针。
        unsafe { contract::oslab_heap_alloc(layout.size(), alignment) }
    }
}

/// 在单 hart 内核中把全局分配和回收转给 C 堆。所有实例共享底层内存。
///
/// # Safety
/// C 分配器修改链表时先保存并关闭 SIE，离开时再恢复，时钟中断无法重入链表操作。
/// 分配成功的块满足请求的长度和对齐要求，在调用 dealloc 之前一直归调用者独占。
unsafe impl GlobalAlloc for OslabGlobalAllocator {
    /// 为 `layout` 分配一块未初始化的连续内存。成功返回满足对齐的首地址，失败返回空指针。
    ///
    /// # Safety
    /// 按 `GlobalAlloc` 的约定，调用者须保证请求的长度非零。非空结果在归还前由调用者独占。
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        // 必须保留 Layout 的对齐要求，不能只把字节数交给底层分配器。
        self.allocate(layout)
    }

    /// 归还 `pointer` 指向的原分配。`_layout` 是申请时的布局，实际跨度由 C 块头给出。
    ///
    /// # Safety
    /// 必须提供同一分配器返回的有效原指针和原布局，确保没有重复释放，之后不再访问此块。
    unsafe fn dealloc(&self, pointer: *mut u8, _layout: Layout) {
        // GlobalAlloc 要求传回仍在使用的原指针。块头里记录了实际大小。
        unsafe { contract::oslab_heap_free(pointer) };
    }
}

/// 启用 `install-global` 时，Rust 的全局分配请求都交给它。
/// 静态实例本身不保存堆内容。手工调用可失败的分配入口时也使用它。
#[cfg_attr(feature = "install-global", global_allocator)]
pub static OSLAB_GLOBAL_ALLOCATOR: OslabGlobalAllocator = OslabGlobalAllocator;

/// 分配未初始化的内核堆内存。用完后调用 [`deallocate`]。
///
/// - `layout`  `size()` 是所需字节数，必须大于 0。`align()` 是字节对齐，取 1 到 4096 之间的 2 的幂，含两端。
///   本堆把小于 16 的对齐提高到 16。构造 [`Layout`] 时，对齐值 0 本身就是无效的。
///
/// 成功返回 `Ok(首地址)`，先初始化再读。长度为 0、对齐超过 4096 或没有足够空间时返回 [`KernelAllocError`]，
/// 其中保留长度、请求的对齐和实际尝试的对齐。
pub fn fallible_allocate(layout: Layout) -> Result<NonNull<u8>, KernelAllocError> {
    // 先保留诊断所需的对齐值。NonNull::new 把 C 返回的空指针变成 None，再补成具体错误。
    let effective_alignment = layout.align().max(KERNEL_HEAP_DEFAULT_ALIGNMENT);
    NonNull::new(OSLAB_GLOBAL_ALLOCATOR.allocate(layout)).ok_or(KernelAllocError {
        size: layout.size(),
        requested_alignment: layout.align(),
        effective_alignment,
    })
}

/// 释放 [`fallible_allocate`] 返回的整块内存。
///
/// - `pointer`  分配得到的原首地址，不接受块内指针。
/// - `layout`  原请求的布局，包括当时传入的对齐值。例如申请时用 8，释放时仍用 8。
///
/// # Safety
/// 指针与布局必须来自同一次成功分配。每块只能归还一次，释放后不能再通过其他指针访问这块内存。
pub unsafe fn deallocate(pointer: NonNull<u8>, layout: Layout) {
    // 保留原布局履行 GlobalAlloc 的回收约定，不根据指针重新猜测对齐。
    unsafe { GlobalAlloc::dealloc(&OSLAB_GLOBAL_ALLOCATOR, pointer.as_ptr(), layout) };
}

/// 查询堆区总字节数，包含块头和对齐填充所需的空间。
///
/// 初始化前返回 0。启动后返回 16 MiB 对应的字节数，分配和释放不改变这个值。
pub fn usable_bytes() -> usize {
    // C 实现只读堆边界，临界区结束时恢复原来的 SIE。
    unsafe { contract::oslab_heap_usable_bytes() }
}

/// 处理调用者无法继续执行的分配失败。
///
/// - `layout`  本次分配请求的原始布局，字节数取自 `size()`，字节对齐取自 `align()`。
///
/// # Panics
/// 将请求大小和至少提高到 16 字节的对齐值交给 panic 处理函数，不再返回。
pub fn handle_infallible_oom(layout: Layout) -> ! {
    // 这里不能把空指针交给需要有效对象的调用方，直接报告原长度和调整后的对齐。
    panic!(
        "oslab-kernel-allocator-oom: size={} alignment={}",
        layout.size(),
        layout.align().max(KERNEL_HEAP_DEFAULT_ALIGNMENT)
    )
}

/// 为启用了分配失败处理的内核接收 Rust 传入的原始 `layout`。
/// 报告本次无法满足的请求后进入 panic 路径，不再返回。
#[cfg(feature = "install-oom-handler")]
#[alloc_error_handler]
fn oslab_alloc_error_handler(layout: Layout) -> ! {
    // 这个分配入口没有错误返回值，把原始布局交给终止路径留下诊断。
    handle_infallible_oom(layout)
}
