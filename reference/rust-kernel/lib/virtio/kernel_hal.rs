// SPDX-License-Identifier: MIT
//! 课程设备用的 Rust HAL。内核只需提供一套 oslab_dma_ops 回调。
//!
//! 在 crate 根引入本模块，然后把 KernelHal 交给 GPU 会话和 VirtIOInput。
//! 只适用于课程单核、轮询、固定 MMIO 平台。回调不能重入设备库。
//! 有自己的共享缓冲区方案时，仍可实现 virtio_drivers::Hal 和 PollPlatform。
use crate::lab_api::{OslabVgpuDmaOps as Ops, OslabVgpuLease as Lease, oslab_dma_ops};
use core::{
    ffi::c_void,
    ptr::{self, NonNull},
    sync::atomic::{AtomicBool, Ordering, fence},
};
use virtio_drivers::{BufferDirection, Hal, PAGE_SIZE};

/// 向队列和帧缓冲提供连续页，为命令、响应和输入事件提供短期缓冲。
pub struct KernelHal;

/// 一段已固定的连续页及取得它时的回调信息。设备完成访问后由 `finish` 显式归还。
struct Pages {
    /// 分配这段内存的操作表。后续固定、换算地址和释放都必须使用同一张表。
    ops: &'static Ops,
    /// 随操作表取得的上下文。驱动只负责原样传回，不解释其中内容。
    ctx: *mut c_void,
    /// 内核签发的租约副本。CPU 用虚拟指针读写，描述符填写来宾物理地址。
    lease: Lease,
}

/// 同时取得内核操作表和上下文，内核未提供回调时返回 `None`。
fn callbacks() -> Option<(&'static Ops, *mut c_void)> {
    let mut ctx = ptr::null_mut();
    // 内核负责保证回调表和上下文在设备使用期间一直有效。
    let ops = unsafe { oslab_dma_ops(&mut ctx).as_ref()? };
    Some((ops, ctx))
}

impl Pages {
    /// 申请 `bytes` 字节并固定给设备，长度须非零。成功返回同时持有两种地址的页记录。
    /// 回调不可用、分配失败、长度或对齐不符、地址校验或固定失败时返回 `None`。
    fn new(bytes: usize) -> Option<Self> {
        let (ops, ctx) = callbacks()?;
        // Lease 只有整数和裸指针。allocate 成功后仍需核对申请范围和对齐。
        let mut lease: Lease = unsafe { core::mem::zeroed() };
        if !unsafe { (ops.allocate)(ctx, bytes, PAGE_SIZE, &mut lease) } {
            return None;
        }
        let mut pa = 0;
        // 用整段长度向内核反查首地址，既核对物理起点，也确认请求没有伸到租约外。
        let valid = !lease.cpu.is_null()
            && lease.bytes == bytes
            && lease.cpu.addr() % PAGE_SIZE == 0
            && lease.gpa != 0
            && lease.gpa % PAGE_SIZE as u64 == 0
            && unsafe { (ops.gpa)(ctx, &lease, 0, bytes, &mut pa) }
            && pa == lease.gpa;
        // 只有核对成功才固定。任一步失败时，驱动还未提交请求，可以直接退回租约。
        if !valid || !unsafe { (ops.pin)(ctx, &mut lease) } {
            unsafe { (ops.release)(ctx, &mut lease) };
            return None;
        }
        Some(Self { ops, ctx, lease })
    }

    /// 解除固定再归还，返回页池是否接收成功。若尚未提交，可直接回滚。否则要确认设备已停止使用整段内存。
    /// Rust 变量离开作用域时设备仍可能忙，不能靠析构时机判断。
    fn finish(&mut self) -> bool {
        unsafe {
            // 先表明设备不再使用它，再请页池核对所有者并回收。
            (self.ops.unpin)(self.ctx, &mut self.lease);
            (self.ops.release)(self.ctx, &mut self.lease)
        }
    }
}

// 上游 share 没有“内存不足”这一返回值。先在可返回失败的 dma_alloc
// 阶段留好一页。固定平台两台输入设备各有 32 个 8 字节事件缓冲。
// 其余槽容纳 GPU 的命令、响应和间接描述符。帧像素另用长驻的连续页。
/// 共享页前部有 64 个小槽，每槽 16 字节，足以容纳两台输入设备的常驻事件。
const SMALL: usize = 64;
/// 共享页后部有 6 个大槽，每槽 512 字节，可放显卡的请求、响应和间接描述符。
const LARGE: usize = 6;
/// 一页内可以跟踪的在途请求数。小请求也能借用空闲的大槽。
const SLOTS: usize = SMALL + LARGE;
// 编译时核对两种槽总共不超过一页。调整数量或尺寸时不能让最后一个请求越过页尾。
const _: () = assert!(SMALL * 16 + LARGE * 512 <= PAGE_SIZE);

/// 把小于 `SLOTS` 的槽号 `i` 换成相对共享页起点的字节偏移。
/// 例如第 63 号小槽从 1008 开始，第 64 号已是第一个大槽，从 1024 开始。
fn offset(i: usize) -> usize {
    // 大槽区要跳过所有小槽，不能把总编号直接乘以 512。
    if i < SMALL {
        i * 16
    } else {
        SMALL * 16 + (i - SMALL) * 512
    }
}

/// 一次尚未完成的短缓冲区交接。归还时要按原地址、原长度和原方向配对。
#[derive(Clone, Copy)]
struct Transfer {
    /// 原始切片的指针和长度。调用者须保留这段内存，直到对应的 `unshare` 完成。
    original: NonNull<[u8]>,
    /// 数据流向决定提交前是否复制输入、完成后是否把设备的输出带回原切片。
    direction: BufferDirection,
}

/// 长驻页和临时请求共用的账目。整页交给队列，短请求只借共享页中的一个槽。
struct Buffers {
    // 每条现代队列最多两次 dma_alloc，另有一份显示帧。
    /// 最多 16 笔长期分配。空位是 `None`，有效项同时保留地址和页数对应的长度。
    pages: [Option<Pages>; 16],
    /// 第一次分配长驻页时一起申请的共享页。最后一笔分配和传输都结束后才可归还。
    scratch: Option<Pages>,
    /// 下标与共享页槽号相同。非空时设备仍可能改写该槽，不能提前借给下一个请求。
    transfers: [Option<Transfer>; SLOTS],
}

impl Buffers {
    /// 分配 `pages` 张连续页并保留一条记录。成功返回物理地址和 CPU 指针。
    /// 零页、换算溢出、无空位、页池不足或共享页建不起来时返回 `None`。
    fn allocate(&mut self, pages: usize) -> Option<(u64, NonNull<u8>)> {
        let size = pages.checked_mul(PAGE_SIZE)?;
        if size == 0 {
            return None;
        }
        let slot = self.pages.iter_mut().find(|entry| entry.is_none())?;
        let mut owned = Pages::new(size)?;
        // 上层的 share 不返回分配失败。趁这里还能报错，提前备好共享页。
        if self.scratch.is_none() {
            let Some(scratch) = Pages::new(PAGE_SIZE) else {
                owned.finish();
                return None;
            };
            self.scratch = Some(scratch);
        }
        let result = (
            owned.lease.gpa,
            NonNull::new(owned.lease.cpu.cast()).unwrap(),
        );
        *slot = Some(owned);
        Some(result)
    }

    /// 按 `pa`、`cpu` 和 `pages` 找到同一笔长期分配，再归还并清空记录。
    /// 参数不匹配或任一归还失败返回 `false`。最后一次释放还要处理共享页。
    /// 若仅共享页归还失败，长期分配的槽已清空，不可拿旧地址重试。
    fn free(&mut self, pa: u64, cpu: NonNull<u8>, pages: usize) -> bool {
        // 三项信息须匹配同一笔记录，不能用某次分配的地址配另一次分配的页数。
        let Some(slot) = self.pages.iter_mut().find(|entry| {
            entry.as_ref().is_some_and(|p| {
                p.lease.gpa == pa
                    && p.lease.cpu == cpu.as_ptr().cast()
                    && Some(p.lease.bytes) == pages.checked_mul(PAGE_SIZE)
            })
        }) else {
            return false;
        };
        if !slot.as_mut().unwrap().finish() {
            return false;
        }
        *slot = None;
        // 队列和在途的小缓冲区都不再依赖这张共享页，才可以拆掉它。
        if self.pages.iter().all(Option::is_none) && self.transfers.iter().all(Option::is_none) {
            if !self.scratch.as_mut().unwrap().finish() {
                return false;
            }
            self.scratch = None;
        }
        true
    }
}

// 核心代码不把表中任何条目的引用带出闭包。回调重入时立即停止，
// 不能在同一个 hart 上持锁等待自己。
/// 在单核上把缓冲区表独占借给 `work`，返回闭包的结果。
/// 回调内再次进入会触发断言，避免产生两个同时有效的可变引用。
fn with_buffers<R>(work: impl FnOnce(&mut Buffers) -> R) -> R {
    /// 进入回调时由假改为真，退出后恢复。这里只检测重入，不会原地等待自己释放。
    static BUSY: AtomicBool = AtomicBool::new(false);
    /// 同一次启动中的全部 DMA 记录。只允许在 `BUSY` 保护的闭包内访问。
    static mut STATE: Buffers = Buffers {
        pages: [const { None }; 16],
        scratch: None,
        transfers: [None; SLOTS],
    };
    // 只在成功占用后构造可变引用。闭包结束，再开放下一次访问。
    assert!(!BUSY.swap(true, Ordering::Acquire), "DMA 回调重入");
    let result = work(unsafe { &mut *(&raw mut STATE) });
    BUSY.store(false, Ordering::Release);
    result
}

// 安全条件由内核 DMA 回调保证。借用结束前，所有页和地址保持有效。
// 每个短缓冲独占一段，在取得 used 记录前不复用，也不提前读回。
unsafe impl Hal for KernelHal {
    /// 给队列申请 `pages` 张相邻物理页。方向参数不影响整页分配。
    /// 成功返回物理起点与 CPU 指针，失败以物理地址 0 表示，此时不能访问占位指针。
    fn dma_alloc(pages: usize, _: BufferDirection) -> (u64, NonNull<u8>) {
        // 失败时的占位指针只满足非空类型，调用者从物理地址为零识别失败。
        with_buffers(|state| state.allocate(pages)).unwrap_or((0, NonNull::dangling()))
    }

    /// 用 `pa`、`cpu` 和 `pages` 归还同一笔分配。成功返回 0，检查或归还失败返回 -1。
    /// 最后释放共享页也可能失败，错误返回不保证原先那组页面仍归驱动。
    ///
    /// # Safety
    /// 调用者必须已停止对整段页的访问，并确认设备也不会继续访问。
    unsafe fn dma_dealloc(pa: u64, cpu: NonNull<u8>, pages: usize) -> i32 {
        // 同时核对两种地址和页数，避免一个过期的页号让另一份租约被提前归还。
        if with_buffers(|state| state.free(pa, cpu, pages)) {
            0
        } else {
            -1
        }
    }

    /// 此平台的寄存器由启动页表直接映射，驱动拿到的是窗口虚拟地址。
    /// 通过这个入口请求转换 PCI 地址会立即停止运行。
    ///
    /// # Safety
    /// 本实现不支持通过 PCI BAR 建立映射，驱动必须选择 MMIO transport。
    unsafe fn mmio_phys_to_virt(_: u64, _: usize) -> NonNull<u8> {
        // 课程的 MMIO 驱动在创建设备时已有窗口。走到这里说明选择了错误的传输方式。
        panic!("课程使用 MMIO transport，不通过 PCI BAR 寻址")
    }

    /// 把 `buffer` 放进一个短期 DMA 槽，按 `direction` 决定是否复制初值，返回槽的物理地址。
    ///
    /// # Safety
    /// 长度须在 1 至 512 字节之间，队列和共享页已建立，尚有合适的空槽。
    /// 原切片与共享槽不能重叠。发送时源字节须已初始化且可读，接收时目标须独占可写。
    /// 双向传输须同时满足两者，以上条件保持到同一笔 `unshare` 结束。
    unsafe fn share(buffer: NonNull<[u8]>, direction: BufferDirection) -> u64 {
        with_buffers(|state| {
            let bytes = buffer.len();
            assert!((1..=512).contains(&bytes));
            // 短请求从第一个小槽开始找，大于 16 字节的请求只能在大槽中找。
            let start = if bytes <= 16 { 0 } else { SMALL };
            let i = (start..SLOTS)
                .find(|&i| state.transfers[i].is_none())
                .expect("设备请求超过本平台可同时在途的描述符数");
            let lease = &state.scratch.as_ref().unwrap().lease;
            let dst = lease.cpu.cast::<u8>().wrapping_add(offset(i));
            unsafe {
                // 只接收设备输出时先擦去上一次的数据。其余方向要把原切片内容带给设备。
                if direction == BufferDirection::DeviceToDriver {
                    dst.write_bytes(0, bytes);
                } else {
                    ptr::copy_nonoverlapping(buffer.cast::<u8>().as_ptr(), dst, bytes);
                }
            }
            state.transfers[i] = Some(Transfer {
                original: buffer,
                direction,
            });
            // 保证数据写入先于描述符发布。给设备的地址与 CPU 使用相同的槽内偏移。
            fence(Ordering::Release);
            lease.gpa + offset(i) as u64
        })
    }

    /// 结束 `pa` 对应的传输。验证 `buffer` 和 `direction`，必要时复制设备写回的字节。
    ///
    /// # Safety
    /// 设备已完成该请求。地址、切片起点和长度、方向必须与 `share` 逐一匹配，
    /// 回写时原切片可独占写入且不与共享槽重叠。每笔传输只能结束一次。
    unsafe fn unshare(pa: u64, buffer: NonNull<[u8]>, direction: BufferDirection) {
        with_buffers(|state| {
            let lease = &state.scratch.as_ref().unwrap().lease;
            let i = (0..SLOTS)
                .find(|&i| lease.gpa + offset(i) as u64 == pa)
                .expect("完成地址不在共享页内");
            // 取出记录后锁仍由本次调用持有。比对的是带有长度的切片指针，不能只比较首地址。
            let entry = state.transfers[i].take().expect("该描述符没有在途请求");
            assert!(ptr::eq(entry.original.as_ptr(), buffer.as_ptr()));
            assert_eq!(entry.direction, direction);
            // 读到完成通知后再访问设备写回的字节。单向发送不应覆盖原缓冲区。
            fence(Ordering::Acquire);
            if direction != BufferDirection::DriverToDevice {
                let src = lease.cpu.cast::<u8>().wrapping_add(offset(i));
                unsafe {
                    ptr::copy_nonoverlapping(src, buffer.cast::<u8>().as_ptr(), buffer.len())
                };
            }
        })
    }
}

impl oslab_virtio_gpu::PollPlatform for KernelHal {
    /// 显卡轮询期间调用内核的短暂停顿回调。没有操作表时直接返回，不主动切换任务。
    fn poll_yield() {
        // 操作和上下文成对使用，不从另一个驱动借用回调。
        if let Some((ops, ctx)) = callbacks() {
            unsafe { (ops.yield_now)(ctx) };
        }
    }
}
