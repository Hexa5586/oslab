//! 连续物理页和 CPU 映射由同一份租约持有。
use crate::physical_pages::{self as pages, Owner};
use core::arch::asm;

/// 一次申请只有三个状态。设备还在用时，即使调用者已经返回也得保留页。
#[derive(Clone, Copy, PartialEq)]
enum State {
    /// 页已分配但未固定。可填充数据、申请固定或归还。
    Cpu,
    /// 已固定，页面不能归还。设备此刻能访问哪些槽，由在途描述符决定。
    Device,
    /// 物理页已还给页池，记录里的旧地址不再授权访问。
    Released,
}

/// 计数按整页，访问按有效字节。固定页后要等设备不再使用，才能解除固定并归还。
pub struct Lease {
    /// 连续页的物理起点，设备用这个地址访问第一个字节。
    physical: usize,
    /// 按页向上取整得到的分配量，归还时需整段匹配。
    pages: usize,
    /// 申请时的有效字节数，不能把末页剩余空间算进去。
    size: usize,
    /// 记录页是否固定、是否已还给页池。释放后不可逆。
    state: State,
}

impl Lease {
    /// 申请 `size` 个有效字节，初始归 CPU 使用。物理首地址须是 `alignment` 的整数倍，
    /// 对齐值至少一页。零长度、取整溢出或没有合适的连续页时返回 `None`。
    pub fn allocate(size: usize, alignment: usize) -> Option<Self> {
        // 先用受检加法向上取整。页池按页分配，子区间仍按字节检查。
        let count = size.checked_add(pages::PAGE_SIZE - 1)? / pages::PAGE_SIZE;
        let physical = pages::allocate_contiguous(Owner::Dma, count, alignment).ok()??;
        Some(Self {
            physical,
            pages: count,
            size,
            state: State::Cpu,
        })
    }

    /// 返回首字节的来宾物理地址。仅对有效租约有意义，交给设备前还要固定页面。
    pub fn physical_base(&self) -> u64 {
        // 设备描述符使用页池返回的物理地址，不要在这里加内核高地址偏移。
        self.physical as u64
    }

    /// 返回请求的字节数。即使占两整页，申请 4097 字节时这里仍返回 4097。
    pub fn requested_size(&self) -> usize {
        // 直接返回原始申请值，乘页数会把末页的对齐余量也算进去。
        self.size
    }

    /// 返回同一段物理页的内核可写别名。裸指针不延长租约，访问前还要确认目标区域没有交给设备读写。
    pub(crate) fn cpu_base(&self) -> *mut u8 {
        // 从实验四起，内核一直用同一段高地址访问普通页池。
        pages::kernel_ptr(self.physical_base())
    }

    /// 从起点偏移 `offset` 字节，查询长 `length` 字节的区间，返回首字节的物理地址。
    /// 区间为空、末端溢出、越过有效长度或租约已释放时返回 `None`。
    pub(crate) fn address_for(&self, offset: usize, length: usize) -> Option<u64> {
        // 申请 4097 字节时，第二页只有偏移 4096 这一个字节能交给设备。
        if self.state == State::Released || length == 0 || offset.checked_add(length)? > self.size
        {
            return None;
        }
        Some((self.physical + offset) as u64)
    }

    /// 固定成功返回 `true`。重复固定或已经释放时返回 `false`。
    /// 例如共享页只需固定一次，驱动可以轮流使用其中的空槽，无需每次都重新固定整页。
    pub(crate) fn pin_for_device(&mut self) -> bool {
        if self.state != State::Cpu {
            return false;
        }
        // 屏障只约束此处之前的访存和随后的写。之后才填好的请求，发布到队列时仍须排序。
        unsafe { asm!("fence rw, w", options(nostack)) };
        self.state = State::Device;
        true
    }

    /// 解除对整段内存的固定，之后才能归还页面。
    ///
    /// # Safety
    /// 必须确认整段内存都不会再被设备访问。尚未提交就失败时可直接回滚，
    /// 已提交则要等相关请求完成或确认设备复位。仅仅超时还不够。
    pub(crate) unsafe fn device_access_completed(&mut self) {
        if self.state == State::Device {
            // 屏障约束读写次序，不会替驱动等待完成通知。
            unsafe { asm!("fence r, rw", options(nostack)) };
            self.state = State::Cpu;
        }
    }

    /// 仅当页池成功接回整段物理页时返回 `true`。设备仍在使用、重复归还或归属核对失败时
    /// 返回 `false`，原状态不变。设备完成后可以再试。
    pub(crate) fn checked_release(&mut self) -> bool {
        if self.state != State::Cpu {
            return false;
        }
        // 页池核对起点、页数和每页归属。先归还成功，再让租约失效。
        if pages::release_contiguous(self.physical, self.pages, Owner::Dma).is_err() {
            return false;
        }
        // 高半区映射仍在，租约已经失效。驱动不能再沿用原来的 CPU 地址。
        self.state = State::Released;
        true
    }
}

impl Drop for Lease {
    /// 离开作用域时尝试收回 CPU 持有的页。若设备仍可能写入，宁可保留占用，
    /// 也不能把这段内存发给另一个任务。
    fn drop(&mut self) {
        if self.state == State::Cpu {
            // 析构没有错误返回值。需要确认结果的驱动在移除记录前显式调用 checked_release。
            let _ = self.checked_release();
        }
    }
}
