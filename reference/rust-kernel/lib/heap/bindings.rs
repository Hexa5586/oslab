// Rust 侧与 core/heap.h 相对应的声明。启动汇编在进入 oslab_main 之前调用初始化函数。

/// 块边界默认按 16 字节对齐。
/// 直接用 C 接口时，传 0 采用此默认值。Rust 的 `Layout` 则要求非零对齐。
pub const KERNEL_HEAP_DEFAULT_ALIGNMENT: usize = 16;
/// 支持的最大对齐为一页。
/// 以字节计。超过这一上限的布局即使所需字节很少，也无法由当前分配器满足。
pub const KERNEL_HEAP_MAX_ALIGNMENT: usize = 4096;
/// 链接脚本为内核堆保留 16 MiB。
/// 这个总数包含分配器自己的块头和填充，不能作为单次申请必定能得到的长度。
pub const HEAP_RESERVED_BYTES: usize = 16 * 1024 * 1024;

unsafe extern "C" {
    /// 启动汇编建立高半区映射后调用一次，准备内核堆。
    ///
    /// 首次成功返回 `true`。布局无效或重复调用返回 `false`，已有分配保持原样。
    ///
    /// # Safety
    /// 仅在本课单 hart 的 S 态启动阶段使用。须先设置好栈、清零 BSS 并建立可写的堆映射。
    pub fn oslab_heap_initialize() -> bool;
    /// 从内核堆申请一块尚未初始化的连续内存。
    ///
    /// - `size`  需要的字节数，至少为 1。空闲块还要能容纳块头和对齐填充。
    /// - `alignment`  首地址的字节对齐。传 0 使用默认的 16，也可传 16 到 4096 之间的 2 的幂，含两端。
    ///
    /// 成功返回首地址，可用范围为从这里起的 `size` 字节。堆未就绪、长度为 0、对齐无效、计算溢出或空间不足返回空指针。
    ///
    /// 用完把原首地址交回 `oslab_heap_free`，不要交回块内地址。
    ///
    /// # Safety
    /// 在本课的单 hart 内核中调用，保证堆的高半区映射有效，允许临时关闭中断。
    /// 非空结果指向未初始化的字节，首次读取前要写入有效内容。
    pub fn oslab_heap_alloc(size: usize, alignment: usize) -> *mut u8;
    /// 归还整块内核堆内存，块头记录了需要收回的范围。
    ///
    /// - `pointer`  本堆分配且尚未释放的原首地址。传空指针无操作。
    ///
    /// # Safety
    /// 不传块内地址，不重复释放。调用后不再通过任何指针访问该块。
    pub fn oslab_heap_free(pointer: *mut u8);
    /// 查询堆区总字节数。
    ///
    /// 初始化前为 0，随后返回整个堆区的长度，包含分配器的管理空间。分配和释放都不会改变它。
    ///
    /// # Safety
    /// 在能读写 sstatus 的 S 态内核中调用。这个查询也会在读取边界时临时关闭中断。
    pub fn oslab_heap_usable_bytes() -> usize;
}
