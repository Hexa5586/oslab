//! 单台 GPU 的独占会话。内核提供寄存器映射和 DMA 回调，原始驱动与显示服务共用同一份归属记录。
use crate::{PollPlatform, VirtioGpu};
use core::{
    cell::UnsafeCell,
    ptr::{self, NonNull},
    sync::atomic::{AtomicBool, Ordering},
};

/// 课程 ABI 的负 EIO，设备初始化、显示或安全停止失败。
const EIO: i32 = -5;
/// 负 EBUSY，端点正在使用或尚未交还。
const EBUSY: i32 = -16;
/// 负 ENODEV，平台未提供设备窗口。
const ENODEV: i32 = -19;
/// 负 EINVAL，输出位置或原始会话句柄无效。
const EINVAL: i32 = -22;

/// 保存同一个端点的长期归属。原始调用者和显示服务只有一方能持有它，空闲时两者都没有。
pub struct Session<H: PollPlatform> {
    /// 当前显示会话拥有的驱动。None 表示没有已启动的显示设备。
    gpu: Option<VirtioGpu<'static, H>>,
    /// 已借给原始调用者的唯一端点。
    raw: Option<NonNull<u32>>,
    /// 无法确认 DMA 结束时记住失败，阻止建立新所有者。
    stop_failed: bool,
}

impl<H: PollPlatform> Session<H> {
    /// 返回没有持有人的空闲会话。
    /// 创建时不探测寄存器，也不申请 DMA 页。返回的会话可以先调用 `stop`，此时直接成功。
    pub const fn new() -> Self {
        // 两个入口都从未占用状态开始，只有无法确认停止时才会锁定失败状态。
        Self {
            gpu: None,
            raw: None,
            stop_failed: false,
        }
    }

    /// 独占已复位的 GPU 并借出它的原始寄存器地址。
    ///
    /// - `mmio`  已发现的设备窗口首地址。没有设备时传空指针。
    ///
    /// 成功返回 `Ok(原地址)`。未发现设备返回 `Err(-19)`，已占用或未完成复位返回 `Err(-16)`。
    ///
    /// # Safety
    /// 非空地址须按 4 字节对齐，指向整页 4096 字节的有效内核映射。保持映射并独占设备直到关闭成功。
    pub unsafe fn open_raw(&mut self, mmio: *mut u32) -> Result<*mut u32, i32> {
        // 原始会话和显示会话互斥，失败保留状态也算端点仍被占用。
        if self.raw.is_some() || self.gpu.is_some() || self.stop_failed {
            return Err(EBUSY);
        }
        // 将空地址转换为 ENODEV。硬件仍在工作时返回 EBUSY。
        let mmio = NonNull::new(mmio).ok_or(ENODEV)?;
        if !unsafe { reset_complete(mmio) } {
            return Err(EBUSY);
        }
        self.raw = Some(mmio);
        Ok(mmio.as_ptr())
    }

    /// 归还当前原始会话，不代替调用者复位设备。
    ///
    /// - `mmio`  本次 [`Self::open_raw`] 成功借出的同一窗口地址。
    ///
    /// 成功返回 0，地址不匹配返回 `-22`，复位未完成返回 `-16`。失败保留原借用。
    pub fn close_raw(&mut self, mmio: *mut u32) -> i32 {
        // current 仅能来自之前成功借出的相同地址，其余地址返回 EINVAL。
        let Some(current) = self.raw.filter(|p| p.as_ptr() == mmio) else {
            return EINVAL;
        };
        // 尚未读回复位完成时保留原始所有权，调用者可稍后重试。
        if !unsafe { reset_complete(current) } {
            return EBUSY;
        }
        self.raw = None;
        0
    }

    /// 独占 GPU，启动显示服务。
    ///
    /// - `mmio`  设备的寄存器窗口地址。未发现设备时传空指针。
    ///
    /// 成功返回 `Ok(())`。未发现设备为 `Err(-19)`，已被占用或尚未复位为 `Err(-16)`，初始化失败为 `Err(-5)`。
    ///
    /// # Safety
    /// 非空地址按 4 字节对齐，对应整个 4096 字节的内核映射。在显示服务使用期间保留映射并独占设备。
    pub unsafe fn start(&mut self, mmio: *mut u32) -> Result<(), i32> {
        // 先拒绝会话冲突，再检查设备存在且当前空闲。
        if self.raw.is_some() || self.gpu.is_some() || self.stop_failed {
            return Err(EBUSY);
        }
        let mmio = NonNull::new(mmio).ok_or(ENODEV)?;
        if !unsafe { reset_complete(mmio) } {
            return Err(EBUSY);
        }
        // region 是固定平台的一页 4096 字节 MMIO 窗口。
        let region = unsafe { core::slice::from_raw_parts_mut(mmio.as_ptr().cast::<u8>(), 4096) };
        match unsafe { VirtioGpu::<H>::attach(region) } {
            Ok(gpu) => {
                self.gpu = Some(gpu);
                Ok(())
            }
            Err(_) => {
                // 初始化失败也要检查设备是否已停。不能让下一次启动覆盖仍可能被设备使用的内存。
                self.stop_failed = !unsafe { reset_complete(mmio) };
                Err(EIO)
            }
        }
    }

    /// 停止显示服务，复位成功后归还设备内存。
    ///
    /// 已空闲或成功停止时返回 `Ok(())`。原始会话占用时为 `Err(-16)`，停止失败为 `Err(-5)`，保留设备可能仍在用的页。
    pub fn stop(&mut self) -> Result<(), i32> {
        // 原始占用不能通过显示停止释放，之前停止失败则报告 EIO。
        if self.raw.is_some() {
            return Err(EBUSY);
        }
        if self.stop_failed {
            return Err(EIO);
        }
        // gpu 缺失表示已经空闲。收到 shutdown 失败时须继续保留该实例。
        let Some(gpu) = self.gpu.as_mut() else {
            return Ok(());
        };
        if gpu.shutdown().is_err() {
            self.stop_failed = true;
            return Err(EIO);
        }
        // shutdown 已确认设备不再访问 DMA 内存。取走实例时，Drop 不必再操作活动设备。
        self.gpu = None;
        Ok(())
    }

    /// 在一次独占借用中准备、复制并提交一帧。
    ///
    /// - `work`  已有驱动且没有停止失败记录时执行一次。返回 `Ok(结果)` 或 `Err(正错误号)`，不能带出帧切片。
    ///
    /// 返回闭包的结果。服务未就绪或停止失败时返回 `Err(5)`，不执行闭包。
    pub fn with_display<R>(
        &mut self,
        work: impl FnOnce(&mut VirtioGpu<'static, H>) -> Result<R, i64>,
    ) -> Result<R, i64> {
        // 失败状态或无驱动时向显示闭包调用方返回正 EIO。
        if self.stop_failed {
            return Err(i64::from(-EIO));
        }
        work(self.gpu.as_mut().ok_or(i64::from(-EIO))?)
    }
}

impl<H: PollPlatform> Default for Session<H> {
    /// 返回与 new 相同的空闲端点状态。
    fn default() -> Self {
        // 此时尚未选择原始访问或显示服务，两个入口都可申请这台设备。
        Self::new()
    }
}

/// 检查 mmio 的设备状态和两条队列是否均已复位。
/// `mmio` 是窗口的 32 位寄存器起点。依次选中控制和光标队列检查就绪位。
/// 设备状态及两个就绪位同时为零才返回 true，这里不会替持有者发起复位。
///
/// # Safety
/// mmio 须持续指向本内核独占、可读写的完整设备寄存器页。
unsafe fn reset_complete(mmio: NonNull<u32>) -> bool {
    // r 以 u32 寻址，字节偏移须除以 4。0x70 对应 Status。
    let r = mmio.as_ptr();
    if unsafe { ptr::read_volatile(r.add(0x70 / 4)) } != 0 {
        return false;
    }
    // queue 依次选择控制和光标队列，0x30 选择队列，0x44 读其 Ready。
    for queue in 0..2 {
        unsafe { ptr::write_volatile(r.add(0x30 / 4), queue) };
        if unsafe { ptr::read_volatile(r.add(0x44 / 4)) } != 0 {
            return false;
        }
    }
    true
}

/// 宏持有的唯一会话。回调重入直接返回 EBUSY，避免同时构造两个可变引用。
#[doc(hidden)]
pub struct SessionSlot<H: PollPlatform> {
    /// 原子占用位，防止独占借用重叠或回调重入。
    busy: AtomicBool,
    /// 受 busy 保护的会话存储。
    session: UnsafeCell<Session<H>>,
}

/// 在课程单 hart 上，原始访问入口和显示入口可共同引用这一份会话槽。
///
/// # Safety
/// 所有借用都经过 `with` 串行化，未获得 busy 的调用不能解引用 session，闭包返回后不留引用。
unsafe impl<H: PollPlatform> Sync for SessionSlot<H> {}

impl<H: PollPlatform> SessionSlot<H> {
    /// 创建可以静态初始化、尚未占用的单会话槽。
    /// 创建时 `busy` 为假。它只表示当前是否有人执行闭包，长期设备归属另记在 `session` 里。
    pub const fn new() -> Self {
        // 先把新会话放进 UnsafeCell。实际取得独占借用要等 with 原子地把 busy 置为真。
        Self {
            busy: AtomicBool::new(false),
            session: UnsafeCell::new(Session::new()),
        }
    }
    /// 尝试独占使用设备会话，不等待其他调用结束。
    ///
    /// - `work`  借用成功后调用一次。可以更新会话状态，结果不能借用内部会话。
    ///
    /// 成功返回 `Ok(闭包结果)`。已有借用或回调重入时立即返回 `Err(-16)`，不执行闭包。
    pub fn with<R>(&self, work: impl FnOnce(&mut Session<H>) -> R) -> Result<R, i32> {
        // 只有把 false 成功改成 true 的调用可以取得可变引用，失败时不读取会话内容。
        self.busy
            .compare_exchange(false, true, Ordering::Acquire, Ordering::Relaxed)
            .map_err(|_| EBUSY)?;
        /// 退出闭包时释放原子占用位，使下一位使用者看到已完成的状态修改。
        struct Release<'a>(&'a AtomicBool);
        impl Drop for Release<'_> {
            /// 结束本次闭包的独占访问，用 Release 与下一次成功的 Acquire 配对。
            fn drop(&mut self) {
                // 闭包对会话的修改要先于占用位的清除，下一位借用者才能读到更新。
                self.0.store(false, Ordering::Release);
            }
        }
        // _release 的生命周期覆盖整次 work 调用。
        let _release = Release(&self.busy);
        Ok(work(unsafe { &mut *self.session.get() }))
    }
}

/// 在内核根模块展开一次，生成原始会话和显示服务的四个 C 入口以及 `with_display`。
///
/// - `module`  尚未使用的模块标识符，例如 `gpu_session`。同一工程只生成一套入口。
/// - `hal`  实现 `PollPlatform` 的类型，例如工程提供的 `KernelHal`，负责设备内存和轮询支持。
///
/// 内核提供 `oslab_gpu_mmio`，没有设备时返回空指针，找到时返回整个已映射的寄存器窗口。
#[macro_export]
macro_rules! kernel_session {
    ($module:ident, $hal:ty) => {
        /// 宏实例绑定当前内核的 HAL 与全局设备会话。
        pub mod $module {
            /// 本模块唯一会话槽，串行管理原始和显示访问。
            static SESSION: $crate::session::SessionSlot<$hal> =
                $crate::session::SessionSlot::new();
            unsafe extern "C" {
                /// 从内核获取当前 GPU 的完整 MMIO 映射，无设备时返回空指针。
                ///
                /// # Safety
                /// 内核须已完成设备发现。非空返回值应指向按 4 字节对齐的一整页寄存器，映射保留至会话关闭。
                fn oslab_gpu_mmio() -> *mut u32;
            }

            /// 独占已经复位的 GPU，取得原始寄存器窗口，和显示服务互斥。
            ///
            /// - `out`（写出）  非空、按 8 字节对齐的可写地址，用来存放一个寄存器窗口指针。仅成功后读取。
            ///
            /// 成功返回 0。空输出返回 `-22`，没有设备返回 `-19`，设备忙或尚未复位返回 `-16`。失败不改输出。
            ///
            /// # Safety
            /// 保证输出位置可写。窗口必须在整个借用期间保持映射，不能另行占用同一设备。
            #[unsafe(no_mangle)]
            pub unsafe extern "C" fn oslab_gpu_open(out: *mut *mut u32) -> i32 {
                // 空的输出位置返回 EINVAL，只有取得 mmio 后才写输出。
                if out.is_null() {
                    return -22;
                }
                SESSION
                    .with(
                        |session| match unsafe { session.open_raw(oslab_gpu_mmio()) } {
                            Ok(mmio) => {
                                unsafe { out.write(mmio) };
                                0
                            }
                            Err(error) => error,
                        },
                    )
                    .unwrap_or_else(|error| error)
            }
            /// 归还借用的原始 GPU 端点。
            ///
            /// - `mmio`  当前会话打开成功时取得的同一个寄存器首地址。先复位设备，再检查归还结果。
            ///
            /// 设备状态和两条队列的 QueueReady 都为 0 时成功，返回 0。地址不符返回 `-22`，尚未复位返回 `-16`，原借用仍有效。
            #[unsafe(no_mangle)]
            pub extern "C" fn oslab_gpu_close(mmio: *mut u32) -> i32 {
                // 指针比对和状态更新在同一次独占访问中完成。槽已占用时直接返回占用错误。
                SESSION
                    .with(|session| session.close_raw(mmio))
                    .unwrap_or_else(|error| error)
            }
            /// 独占 GPU 并启动显示服务。不能同时持有原始会话。
            ///
            /// 成功返回 0。重复启动或设备被占用返回 `-16`，无设备返回 `-19`，准备失败返回 `-5`。
            #[unsafe(no_mangle)]
            pub extern "C" fn oslab_display_start() -> i32 {
                // 在闭包内取得设备窗口，借用期间不能让另一入口接管设备。
                SESSION
                    .with(|session| {
                        unsafe { session.start(oslab_gpu_mmio()) }.map_or_else(|error| error, |_| 0)
                    })
                    .unwrap_or_else(|error| error)
            }
            /// 停止显示，确认设备复位以后才归还 DMA 资源。
            ///
            /// 成功或原本未启动时返回 0。原始会话占用设备返回 `-16`，停止失败返回 `-5`，保留设备可能还在使用的内存。
            #[unsafe(no_mangle)]
            pub extern "C" fn oslab_display_stop() -> i32 {
                // 即使尚未启动显示也先取得槽，避免重入干扰正在进行的复位操作。
                SESSION
                    .with(|session| session.stop().map_or_else(|error| error, |_| 0))
                    .unwrap_or_else(|error| error)
            }
            /// 在一次独占借用中准备、复制并提交一帧。
            ///
            /// - `work`  显示服务就绪时执行一次，结果为 `Ok(结果)` 或 `Err(正错误号)`。驱动和帧切片都不能逃出闭包。
            ///
            /// 返回闭包的结果。会话冲突时返回 `Err(16)`，服务未就绪时返回 `Err(5)`，这两种情况都不执行闭包。
            pub fn with_display<R>(
                work: impl FnOnce(&mut $crate::VirtioGpu<'static, $hal>) -> Result<R, i64>,
            ) -> Result<R, i64> {
                // with 的外层错误是负的会话错误码，向显示调用者返回前转成正数。
                // 闭包本身使用正错误号，因此问号只展开最外层 Result。
                SESSION
                    .with(|session| session.with_display(work))
                    .map_err(|error| i64::from(-error))?
            }
        }
    };
}

/// 用一页数组模拟寄存器，检查端点互斥、复位和回调重入。以下测试不建立真正的 GPU 队列。
#[cfg(test)]
mod tests {
    use super::*;
    use virtio_drivers::{BufferDirection, Hal};
    /// 原始端点借用测试专用的 HAL，若意外发生 DMA 操作就使测试失败。
    struct NoDma;
    /// 只为原始端点测试满足平台接口。各个 DMA 入口一旦执行就使测试失败。
    ///
    /// # Safety
    /// 这些方法在产生设备地址、解引用指针或转移所有权前就停止，不能把这个实现用于实际设备。
    unsafe impl Hal for NoDma {
        /// 真实分配器接收页数及设备访问方向，返回设备地址和 CPU 指针。
        /// 原始会话不应分配内存，这两个形参用 `_` 忽略，误调立即触发 panic。
        fn dma_alloc(_: usize, _: BufferDirection) -> (u64, NonNull<u8>) {
            // 走到这里说明原始寄存器测试意外启动了请求队列或申请了缓冲区。
            panic!("raw不分配DMA")
        }
        /// 真实回收需要设备地址、CPU 原指针和原页数。测试中三项都用 `_` 忽略，误调触发 panic。
        ///
        /// # Safety
        /// 只有确认设备停止访问后，才能用同一次成功分配给出的三项信息归还内存。本替身不产生分配。
        unsafe fn dma_dealloc(_: u64, _: NonNull<u8>, _: usize) -> i32 {
            // 测试没有分配过页，不能把传入的地址交给真实分配器。
            panic!("raw不释放DMA")
        }
        /// 接口接收 MMIO 物理地址和字节数，返回 CPU 可访问的指针。
        /// 测试已经用数组提供寄存器，两个参数均用 `_` 忽略，误调触发 panic。
        ///
        /// # Safety
        /// 真实调用应提供已识别设备的完整区间并保证映射有效，不能把任意地址当作寄存器。
        unsafe fn mmio_phys_to_virt(_: u64, _: usize) -> NonNull<u8> {
            // 模拟寄存器已有可用的数组指针，无需建立新的地址映射。
            panic!("不转换MMIO")
        }
        /// 共享缓冲区时需传入切片指针和设备访问方向，得到设备地址。
        /// 原始会话不会提交描述符，这两个参数均用 `_` 忽略，误调触发 panic。
        ///
        /// # Safety
        /// 共享期间应保证原缓冲区存活，并按指定的方向约束读写。这个替身不发起共享。
        unsafe fn share(_: NonNull<[u8]>, _: BufferDirection) -> u64 {
            // 原始访问只操作寄存器，不该把内存地址写入设备队列。
            panic!("raw不共享buffer")
        }
        /// 结束共享需要原设备地址、切片指针和方向。三项均用 `_` 忽略，误调触发 panic。
        ///
        /// # Safety
        /// 只有设备已交回缓冲区，且三项与一次成功的共享相符时才能调用，不能重复解除。
        unsafe fn unshare(_: u64, _: NonNull<[u8]>, _: BufferDirection) {
            // 本测试没有任何已交给设备的缓冲区，回收请求本身就说明流程有误。
            panic!("raw不回收buffer")
        }
    }
    impl PollPlatform for NoDma {
        /// 测试直接改写模拟寄存器，无须等待宿主处理请求，此回调立即返回。
        fn poll_yield() {
            // 数组写入立即可见，此处无需切换到其他任务。
        }
    }

    /// 初始空闲可重复停止，空设备地址不能启动原始或显示会话。
    #[test]
    fn idle_stop_and_missing_device() {
        let mut session = Session::<NoDma>::new();
        // 连续停止两次验证空闲操作可重复，再用空指针模拟内核没有发现 GPU。
        assert_eq!(session.stop(), Ok(()));
        assert_eq!(session.stop(), Ok(()));
        assert_eq!(unsafe { session.open_raw(ptr::null_mut()) }, Err(ENODEV));
        assert_eq!(unsafe { session.start(ptr::null_mut()) }, Err(ENODEV));
    }

    /// 1024 个 32 位字模拟一页寄存器，检查抢占失败时原持有人不变。
    #[test]
    fn raw_conflicts_preserve_the_owner() {
        let mut regs = [0_u32; 1024];
        let mmio = regs.as_mut_ptr();
        let mut session = Session::<NoDma>::new();
        assert_eq!(unsafe { session.open_raw(mmio) }, Ok(mmio));
        // 显示启动、显示停止和第二次原始打开都不能夺走 mmio。传错地址也不能关闭它。
        assert_eq!(session.stop(), Err(EBUSY));
        assert_eq!(unsafe { session.start(mmio) }, Err(EBUSY));
        assert_eq!(unsafe { session.open_raw(mmio) }, Err(EBUSY));
        assert_eq!(session.close_raw(ptr::null_mut()), EINVAL);
        // 只有原窗口可以归还一次。成功后会话应回到空闲，第二次归还同一地址无效。
        assert_eq!(session.close_raw(mmio), 0);
        assert_eq!(session.stop(), Ok(()));
        assert_eq!(session.close_raw(mmio), EINVAL);
    }

    /// Status 中 DRIVER_OK 的掩码为 4。状态未清零时，原始持有人无法交还设备。
    #[test]
    fn unfinished_reset_keeps_raw_ownership() {
        let mut regs = [0_u32; 1024];
        let mmio = regs.as_mut_ptr();
        let mut session = Session::<NoDma>::new();
        assert_eq!(unsafe { session.open_raw(mmio) }, Ok(mmio));
        // 用 0x70 字节偏移写入 DRIVER_OK，模拟设备仍在处理前一会话的工作。
        unsafe { ptr::write_volatile(mmio.add(0x70 / 4), 4) };
        assert_eq!(session.close_raw(mmio), EBUSY);
        assert_eq!(session.stop(), Err(EBUSY));
        // 先前的关闭失败没有撤销原借用。将 Status 清零，才可以用同一地址成功归还。
        unsafe { ptr::write_volatile(mmio.add(0x70 / 4), 0) };
        assert_eq!(session.close_raw(mmio), 0);
    }

    /// 在已独占的闭包中再次进入同一槽会报告 EBUSY，退出后仍可访问。
    #[test]
    fn reentrant_call_returns_busy() {
        let slot = SessionSlot::<NoDma>::new();
        // 外层拿到槽，内层立刻收到 EBUSY。外层返回后 Drop 清除标记，下一次调用能成功。
        assert_eq!(slot.with(|_| slot.with(|_| ())), Ok(Err(EBUSY)));
        assert_eq!(slot.with(|session| session.stop()), Ok(Ok(())));
    }
}
