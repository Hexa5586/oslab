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

struct Pages {
    ops: &'static Ops,
    ctx: *mut c_void,
    lease: Lease,
}

fn callbacks() -> Option<(&'static Ops, *mut c_void)> {
    let mut ctx = ptr::null_mut();
    // 内核负责保证回调表和上下文在设备使用期间一直有效。
    let ops = unsafe { oslab_dma_ops(&mut ctx).as_ref()? };
    Some((ops, ctx))
}

impl Pages {
    fn new(bytes: usize) -> Option<Self> {
        let (ops, ctx) = callbacks()?;
        // Lease 只有整数和裸指针。allocate 成功后仍需核对申请范围和对齐。
        let mut lease: Lease = unsafe { core::mem::zeroed() };
        if !unsafe { (ops.allocate)(ctx, bytes, PAGE_SIZE, &mut lease) } {
            return None;
        }
        let mut pa = 0;
        let valid = !lease.cpu.is_null()
            && lease.bytes == bytes
            && lease.cpu.addr() % PAGE_SIZE == 0
            && lease.gpa != 0
            && lease.gpa % PAGE_SIZE as u64 == 0
            && unsafe { (ops.gpa)(ctx, &lease, 0, bytes, &mut pa) }
            && pa == lease.gpa;
        if !valid || !unsafe { (ops.pin)(ctx, &mut lease) } {
            unsafe { (ops.release)(ctx, &mut lease) };
            return None;
        }
        Some(Self { ops, ctx, lease })
    }

    // 只在收到设备完成或停止确认后调用。不能靠 Drop 的时间推断设备进度。
    fn finish(&mut self) -> bool {
        unsafe {
            (self.ops.unpin)(self.ctx, &mut self.lease);
            (self.ops.release)(self.ctx, &mut self.lease)
        }
    }
}

// 上游 share 没有“内存不足”这一返回值。先在可返回失败的 dma_alloc
// 阶段留好一页。固定平台两台输入设备各有 32 个 8 字节事件缓冲。
// 其余槽容纳 GPU 的命令、响应和间接描述符。帧像素另用长驻的连续页。
const SMALL: usize = 64;
const LARGE: usize = 6;
const SLOTS: usize = SMALL + LARGE;
const _: () = assert!(SMALL * 16 + LARGE * 512 <= PAGE_SIZE);

fn offset(i: usize) -> usize {
    if i < SMALL {
        i * 16
    } else {
        SMALL * 16 + (i - SMALL) * 512
    }
}

#[derive(Clone, Copy)]
struct Transfer {
    original: NonNull<[u8]>,
    direction: BufferDirection,
}

struct Buffers {
    // 每条现代队列最多两次 dma_alloc，另有一份显示帧。
    pages: [Option<Pages>; 16],
    scratch: Option<Pages>,
    transfers: [Option<Transfer>; SLOTS],
}

impl Buffers {
    fn allocate(&mut self, pages: usize) -> Option<(u64, NonNull<u8>)> {
        let size = pages.checked_mul(PAGE_SIZE)?;
        if size == 0 {
            return None;
        }
        let slot = self.pages.iter_mut().find(|entry| entry.is_none())?;
        let mut owned = Pages::new(size)?;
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

    fn free(&mut self, pa: u64, cpu: NonNull<u8>, pages: usize) -> bool {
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
fn with_buffers<R>(work: impl FnOnce(&mut Buffers) -> R) -> R {
    static BUSY: AtomicBool = AtomicBool::new(false);
    static mut STATE: Buffers = Buffers {
        pages: [const { None }; 16],
        scratch: None,
        transfers: [None; SLOTS],
    };
    assert!(!BUSY.swap(true, Ordering::Acquire), "DMA 回调重入");
    let result = work(unsafe { &mut *(&raw mut STATE) });
    BUSY.store(false, Ordering::Release);
    result
}

// 安全条件由内核 DMA 回调保证。借用结束前，所有页和地址保持有效。
// 每个短缓冲独占一段，在取得 used 记录前不复用，也不提前读回。
unsafe impl Hal for KernelHal {
    fn dma_alloc(pages: usize, _: BufferDirection) -> (u64, NonNull<u8>) {
        with_buffers(|state| state.allocate(pages)).unwrap_or((0, NonNull::dangling()))
    }

    unsafe fn dma_dealloc(pa: u64, cpu: NonNull<u8>, pages: usize) -> i32 {
        if with_buffers(|state| state.free(pa, cpu, pages)) {
            0
        } else {
            -1
        }
    }

    unsafe fn mmio_phys_to_virt(_: u64, _: usize) -> NonNull<u8> {
        panic!("课程使用 MMIO transport，不通过 PCI BAR 寻址")
    }

    unsafe fn share(buffer: NonNull<[u8]>, direction: BufferDirection) -> u64 {
        with_buffers(|state| {
            let bytes = buffer.len();
            assert!((1..=512).contains(&bytes));
            let start = if bytes <= 16 { 0 } else { SMALL };
            let i = (start..SLOTS)
                .find(|&i| state.transfers[i].is_none())
                .expect("设备请求超过本平台可同时在途的描述符数");
            let lease = &state.scratch.as_ref().unwrap().lease;
            let dst = lease.cpu.cast::<u8>().wrapping_add(offset(i));
            unsafe {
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
            fence(Ordering::Release);
            lease.gpa + offset(i) as u64
        })
    }

    unsafe fn unshare(pa: u64, buffer: NonNull<[u8]>, direction: BufferDirection) {
        with_buffers(|state| {
            let lease = &state.scratch.as_ref().unwrap().lease;
            let i = (0..SLOTS)
                .find(|&i| lease.gpa + offset(i) as u64 == pa)
                .expect("完成地址不在共享页内");
            let entry = state.transfers[i].take().expect("该描述符没有在途请求");
            assert!(ptr::eq(entry.original.as_ptr(), buffer.as_ptr()));
            assert_eq!(entry.direction, direction);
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
    fn poll_yield() {
        if let Some((ops, ctx)) = callbacks() {
            unsafe { (ops.yield_now)(ctx) };
        }
    }
}
