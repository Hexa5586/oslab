//! Virtio-MMIO v2 和 Virtio-GPU 二维显示驱动，使用工程中固定版本的上游队列与传输实现。
//! 内核提供 Hal 和 MMIO 映射。本模块准备帧缓冲、提交显示命令并等待匹配的完成编号。
//! Hal 必须正确管理 DMA 页的所有权、共享期间的固定与地址转换，不能随意释放借用页。
//! 设备状态和两条队列的 QueueReady 均读回零以后，才可释放队列和帧缓冲。
//!
//! 一帧图像有三组尺寸。调用者按逻辑宽高填写紧排字节，驱动把过短的边补到 16 像素，
//! 这些像素在设备资源中按 1280 像素的固定行距排列。例如 4×3 的图输入共 48 字节，
//! 实际取左上角 16×16 的区域显示，资源中两行的起点相隔 5120 字节。
//! 上游驱动代码位于 vendor，物理分配器、页表和调度由内核实现。
//! 可以按 `attach`、`prepare_frame`、`present_frame`、`shutdown` 的顺序阅读。

#![no_std]
#![deny(unsafe_op_in_unsafe_fn)]

/// 固定端点的原始访问和显示会话入口。
pub mod session;

use core::{
    mem::ManuallyDrop,
    ptr::NonNull,
    sync::atomic::Ordering,
};
use virtio_drivers::{
    BufferDirection, Hal,
    queue::VirtQueue,
    transport::{DeviceType, Transport, mmio::{MmioError, MmioTransport, VirtIOHeader}},
};
use zerocopy::{Immutable, IntoBytes, KnownLayout};



/// 一次只发送一条命令，一个描述符供设备读，一个供设备写响应。
const QUEUE_SIZE: usize = 2;
/// 本驱动独占一个非零资源编号，创建、绑定与显示时沿用它。251 是实现选值。
const FRAME_RESOURCE: u32 = 251;
/// 课程显示 ABI 接受的最大逻辑宽度，单位为像素。
const MAX_FRAME_WIDTH: u32 = 1280;
/// 课程显示 ABI 接受的最大逻辑高度，单位为像素。
const MAX_FRAME_HEIGHT: u32 = 720;
/// 固定 QEMU 要求扫描输出每个方向至少 16 像素，更小的逻辑帧由驱动扩展。
const MIN_SCANOUT_DIMENSION: u32 = 16;
/// 最大分配按 BGRA8888 每像素四字节计算，允许后续复用同一资源。
const FRAME_BYTES: usize = (MAX_FRAME_WIDTH * MAX_FRAME_HEIGHT * 4) as usize;
/// 状态复位观察的轮次上限，由实现选取，不能当成时钟期限。
const POLL_LIMIT: usize = 1_000_000;

bitflags::bitflags! {
    /// 按 Virtio 特性编号构成位图，协商结果决定可使用的队列能力。
    #[derive(Clone, Copy, Debug, Eq, PartialEq)]
    struct GpuFeatures: u64 {
        /// GPU 专用第 1 位，表示设备可提供 EDID。
        const EDID = 1 << 1;
        /// 公共第 28 位，允许使用间接描述符表。
        const RING_INDIRECT_DESC = 1 << 28;
        /// 公共第 29 位，通过事件索引协商通知时机。
        const RING_EVENT_IDX = 1 << 29;
        /// 公共第 32 位，表示现代 Virtio 接口。
        const VERSION_1 = 1 << 32;
    }
}

/// 同步队列轮询所需的平台接口，继承上游 Hal 的 DMA 和地址转换要求。
/// 回调提供短暂停顿等轮询提示，QEMU可在宿主线程处理设备。
/// 任务切换由内核在现场可恢复、相关锁与共享状态借用已结束的安全边界安排。
pub trait PollPlatform: Hal {
    /// 在轮询间提供等待提示，不要求每次回调都切换任务。
    /// 回调不接收参数，也不返回设备状态。返回后仍要读队列或设备寄存器，才能判断是否完成。
    fn poll_yield();
}

/// 设备发现、协商、提交或关闭过程中报告的错误。超时时必须保留可能仍由设备访问的内存。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 选中的 transport 不是现代 Virtio GPU。
    WrongDevice,
    /// 设备队列不足以放入一组请求/响应。
    QueueTooSmall,
    /// transport 或 GPU 拒绝操作。
    Device,
    /// 设备未返回预期的成功类型，或查询结果表明输出 0 没有启用。
    CommandRejected {
        /// 已提交命令的协议编号，指出哪一步没有得到预期结果。
        command: u32,
        /// 响应头中的实际类型。查询显示信息时还须检查 enabled，类型正确也可能失败。
        response: u32
    },
    /// RESOURCE_FLUSH 没有确认本次请求的 fence。
    FlushRejected {
        /// 实际响应类型，成功且不带额外数据时应为 0x1100。
        response: u32,
        /// 设备返回的标志。第 0 位为 1 才表示回应了同步请求。
        flags: u32,
        /// 设备回显的 64 位完成编号，须与这一帧提交的编号完全一致。
        fence_id: u64
    },
    /// 分离环队列无法发布或回收描述符链。
    Queue,
    /// 等待设备复位或队列停用超过轮询上限。未确认停止前保留设备仍可能访问的存储。
    Timeout,
    /// DMA 帧缓冲分配失败。
    OutOfMemory,
    /// 尺寸或显示几何计算不合法。
    InvalidGeometry,
    /// FDT 被截断、格式损坏或超出支持范围。
    InvalidFdt,
    /// 收集到第九个非空 Virtio-MMIO 窗口，超过当前平台的八项容量。
    TooManyMmioRegions,
}

impl From<MmioError> for Error {
    /// 将构造 MMIO transport 失败归入端点不匹配。
    /// 形参写成 `_`，不需要区分具体的 `MmioError`。调用者统一收到 `WrongDevice`，不会取得传输对象。
    fn from(_: MmioError) -> Self {
        // 此时还没有发出显示请求，不能把初始化错误报成某条命令被拒绝。
        Self::WrongDevice
    }
}

/// 刷新完成后交给上层的结果。宽高沿用用户请求的逻辑尺寸，编号来自设备确认的这次刷新。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct FrameEvidence {
    /// 原图每行的像素个数，不含右侧补齐的列。
    pub width: u32,
    /// 原图的行数，不含底部补齐的行。
    pub height: u32,
    /// 设备响应回显并经过验证的 fence ID。
    pub fence_id: u64,
}

/// 设备树中 virtio,mmio 节点 reg 属性描述的物理 MMIO 区间。
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct MmioRegion {
    /// 客体物理起点。内核要先用设备内存属性映射它，再去读寄存器。
    pub base: u64,
    /// 区间字节数。
    pub size: u64,
}

/// 从已映射的设备树中读取 Virtio MMIO 窗口信息。
///
/// - `fdt`  从设备树头开始的只读字节，至少覆盖 40 字节头部和头部给出的整个 `totalsize` 范围。
///
/// 成功返回窗口数组和有效项数，只有前 0 到 8 个有效项可以继续探测。设备树无效时返回错误。
/// 只解析每个节点 `reg` 的第一组起点和长度，最多嵌套 32 层。第九个非空匹配窗口返回
/// `TooManyMmioRegions`。遇到不支持的字段宽度、越界或未知标签返回 `InvalidFdt`。
///
/// 这些只是设备树条目。仍要映射窗口、检查设备头。`DeviceID` 为 0 的槽位没有设备。
pub fn virtio_mmio_regions(fdt: &[u8]) -> Result<([MmioRegion; 8], usize), Error> {
    /// 标准 FDT 头有十个大端 32 位字段。
    const FDT_HEADER: usize = 40;
    /// 结构块标签 1 开始一个带名称的节点。
    const BEGIN_NODE: u32 = 1;
    /// 结构块标签 2 结束当前节点。
    const END_NODE: u32 = 2;
    /// 结构块标签 3 引入属性长度、名称偏移及值。
    const PROP: u32 = 3;
    /// 标签 4 不带载荷，跳过即可。
    const NOP: u32 = 4;
    /// 标签 9 表示整块结构树结束。
    const END: u32 = 9;
    // 头长不足或魔数与 FDT 固定值不符，不能解释接下来的偏移。
    if fdt.len() < FDT_HEADER || be32(fdt, 0)? != 0xd00d_feed {
        return Err(Error::InvalidFdt);
    }
    // total 是头中声明的总长。偏移 8、12 给出结构块、字符串块起点。
    let total = be32(fdt, 4)? as usize;
    let struct_off = be32(fdt, 8)? as usize;
    let strings_off = be32(fdt, 12)? as usize;
    // 头的偏移 32、36 依次给这两个块中的字符串块长度、结构块长度。
    let strings_size = be32(fdt, 32)? as usize;
    let struct_size = be32(fdt, 36)? as usize;
    // struct_end、strings_end 是不包含的末端，须能表示且落在 total 内。
    let struct_end = struct_off.checked_add(struct_size).ok_or(Error::InvalidFdt)?;
    let strings_end = strings_off.checked_add(strings_size).ok_or(Error::InvalidFdt)?;
    if total > fdt.len() || struct_off < FDT_HEADER || struct_end > total
        || strings_off < FDT_HEADER || strings_end > total
    {
        return Err(Error::InvalidFdt);
    }

    /// 一层解析状态，记录子节点编码宽度、父层定义的 reg 宽度、兼容性和候选窗口。
    #[derive(Clone, Copy)]
    struct Node {
        /// 本节点规定其子节点地址占几个 cell。
        addr_cells: u32,
        /// 本节点规定其子节点大小占几个 cell。
        size_cells: u32,
        /// 父节点规定本节点 reg 地址占几个 cell。
        parent_addr: u32,
        /// 父节点规定本节点 reg 大小占几个 cell。
        parent_size: u32,
        /// compatible 字符串列表中是否找到 virtio,mmio。
        virtio: bool,
        /// 从本节点 reg 的第一组地址与长度解出的候选物理窗口。
        reg: MmioRegion
    }
    /// 空节点采用根的默认值，即地址两个 cell、长度一个 cell。
    const EMPTY: Node = Node { addr_cells: 2, size_cells: 1, parent_addr: 2, parent_size: 1, virtio: false, reg: MmioRegion { base: 0, size: 0 } };
    // stack 是最多 32 层的工作栈，depth 是已打开节点数。
    let mut stack = [EMPTY; 32];
    let mut depth = 0usize;
    // regions 最多保存平台的八个窗口，count 是已发现数，cursor 是结构块位置。
    let mut regions = [MmioRegion { base: 0, size: 0 }; 8];
    let mut count = 0usize;
    let mut cursor = struct_off;
    while cursor < struct_end {
        // token 占一个大端字，标签载荷从当前 cursor 再加 4 开始。
        let token = be32(fdt, cursor)?;
        cursor = cursor.checked_add(4).ok_or(Error::InvalidFdt)?;
        match token {
            BEGIN_NODE => {
                // 超过栈容量时拒绝。nul 限定本节点名称，包含结尾零后向 4 字节对齐。
                if depth == stack.len() { return Err(Error::InvalidFdt); }
                let nul = fdt.get(cursor..struct_end).and_then(|tail| tail.iter().position(|b| *b == 0))
                    .ok_or(Error::InvalidFdt)?;
                cursor = cursor.checked_add(nul + 1).ok_or(Error::InvalidFdt)?;
                cursor = align4(cursor).ok_or(Error::InvalidFdt)?;
                // 根节点使用默认宽度，嵌套节点从父层取得地址与长度的 cell 数。
                let (addr, size) = if depth == 0 { (2, 1) } else {
                    (stack[depth - 1].addr_cells, stack[depth - 1].size_cells)
                };
                stack[depth] = Node { addr_cells: addr, size_cells: size, parent_addr: addr,
                    parent_size: size, virtio: false, reg: MmioRegion::default() };
                depth += 1;
            }
            END_NODE => {
                // 无匹配节点时不能出栈。node 保存刚刚结束的那一层。
                if depth == 0 { return Err(Error::InvalidFdt); }
                depth -= 1;
                let node = stack[depth];
                // 只收集匹配的非空 MMIO 窗口，第九个窗口超出平台数组容量。
                if node.virtio && node.reg.size != 0 {
                    if count == regions.len() { return Err(Error::TooManyMmioRegions); }
                    regions[count] = node.reg;
                    count += 1;
                }
            }
            PROP => {
                // 属性必须属于当前节点。len 是值长度，name_off 是字符串块中的名称偏移。
                if depth == 0 { return Err(Error::InvalidFdt); }
                let len = be32(fdt, cursor)? as usize;
                let name_off = be32(fdt, cursor + 4)? as usize;
                cursor = cursor.checked_add(8).ok_or(Error::InvalidFdt)?;
                // value_end 限定值的范围。name_start、name_tail、name_len 用于定位完整的零结尾名称。
                let value_end = cursor.checked_add(len).ok_or(Error::InvalidFdt)?;
                if value_end > struct_end { return Err(Error::InvalidFdt); }
                let name_start = strings_off.checked_add(name_off).ok_or(Error::InvalidFdt)?;
                let name_tail = fdt.get(name_start..strings_end).ok_or(Error::InvalidFdt)?;
                let name_len = name_tail.iter().position(|b| *b == 0).ok_or(Error::InvalidFdt)?;
                // name 与 value 分别借用两个块，node 是当前栈顶正在解析的节点。
                let name = &name_tail[..name_len];
                let value = &fdt[cursor..value_end];
                let node = &mut stack[depth - 1];
                // 单个 cell 是 4 字节。两个宽度属性描述当前节点的子节点。
                if name == b"#address-cells" && len == 4 {
                    node.addr_cells = be32(value, 0)?;
                } else if name == b"#size-cells" && len == 4 {
                    node.size_cells = be32(value, 0)?;
                // compatible 可含多个零结尾字符串，匹配任意一个 virtio,mmio 即可。
                } else if name == b"compatible" {
                    node.virtio = value.split(|b| *b == 0).any(|part| part == b"virtio,mmio");
                } else if name == b"reg" {
                    // FDT 总线可声明 #size-cells=0（如 /cpus），此时 size=0。
                    // 元数据本身合法，但不能描述 GPU MMIO；下方按非零 size 过滤。
                    if !(1..=2).contains(&node.parent_addr) || node.parent_size > 2 {
                        return Err(Error::InvalidFdt);
                    }
                    // ac、sc 是 reg 中地址、长度的 cell 数，cells 是第一组所需字节数。
                    // 每个 FDT cell 是一个大端 32 位字；u64 最多组合两个。
                    let ac = node.parent_addr as usize;
                    let sc = node.parent_size as usize;
                    let cells = ac.checked_add(sc).and_then(|n| n.checked_mul(4)).ok_or(Error::InvalidFdt)?;
                    // 当前 reg 至少须包含第一组完整地址和大小，尾部截断时不得发布这个窗口。
                    if len < cells { return Err(Error::InvalidFdt); }
                    node.reg = MmioRegion { base: be_cells(value, 0, ac)?, size: be_cells(value, ac * 4, sc)? };
                }
                // 每个属性后恢复 4 字节对齐，填充也不能越出结构块。
                cursor = align4(value_end).ok_or(Error::InvalidFdt)?;
                // 向上对齐可能跨过最后一段合法填充，所以要在取下一个 token 前再检查一次。
                if cursor > struct_end { return Err(Error::InvalidFdt); }
            }
            // NOP 没有附加数据，END 交付结果，未知标签及缺失 END 都是格式错误。
            NOP => {}
            END => return Ok((regions, count)),
            // 未知 token 的载荷长度无法确定，继续扫描可能把数据当成标签。
            _ => return Err(Error::InvalidFdt),
        }
    }
    Err(Error::InvalidFdt)
}

/// 一个 GPU 会话，独占 MMIO transport、两条队列和 DMA 帧缓冲。
/// 用 `ManuallyDrop` 把释放推迟到设备状态和两条队列都确认停止之后。
/// 如果复位无法确认，保留 DMA 内存，避免设备继续访问已经回收的页。
pub struct VirtioGpu<'a, H: PollPlatform> {
    /// 本会话独占的 MMIO transport，复位确认后手动释放。
    transport: ManuallyDrop<MmioTransport<'a>>,
    /// 协议队列 0，承载二维控制命令及响应。
    control: ManuallyDrop<VirtQueue<H, QUEUE_SIZE>>,
    /// 协议队列 1，保存光标队列及其 DMA 存储。
    cursor: ManuallyDrop<VirtQueue<H, QUEUE_SIZE>>,
    /// 帧缓冲对应的设备物理地址、CPU 非空指针和已分配页数。
    framebuffer: Option<(u64, NonNull<u8>, usize)>,
    /// 设备端是否已建立持久资源并绑定帧缓冲。
    resource_ready: bool,
    /// 已准备但尚未提交的一帧的逻辑宽高。
    staged: Option<(u32, u32)>,
    /// 下一次刷新要求设备回显的非零 fence 序号。
    next_fence: u64,
    /// 协议失败或开始关闭时置位，阻止继续写入或提交新的图像。
    failed: bool,
    /// 一条现用控制命令最多占 56 字节，64 字节暂存区可容纳完整结构。
    command: [u8; 64],
    /// 响应暂存区留足本驱动所读的控制头和显示信息。
    response: [u8; 512],
    /// 尚有活动的 transport/队列须在 shutdown 中停止和归还。
    active: bool,
}

impl<'a, H: PollPlatform> VirtioGpu<'a, H> {
    /// 接入已发现的现代 Virtio GPU，协商功能并建立队列。
    ///
    /// - `region`（读写）  设备寄存器的独占映射。课程窗口长 4096 字节，首地址按 4 字节对齐。
    ///
    /// 成功取得设备驱动。区间不足一页或设备不符返回 `WrongDevice`，协商或建队失败返回对应的驱动错误。
    /// 控制队列和光标队列都必须能容纳两个描述符。最后查询显示信息，确认输出 0 已启用。
    /// 取得对象后仍未分配像素区，第一次调用 `prepare_frame` 时才申请。
    ///
    /// # Safety
    /// 整个设备区间须使用正确的设备内存属性。在 `'a` 期间保持映射有效，不对同一组寄存器另建传输对象。
    pub unsafe fn attach(region: &'a mut [u8]) -> Result<Self, Error> {
        // 课程 MMIO 槽占一页，少于 0x1000 字节不足以作为完整窗口交给驱动。
        if region.len() < 0x1000 {
            return Err(Error::WrongDevice);
        }
        // header 指向窗口首个 VirtIOHeader，transport 在本次会话中独占它。
        let header = NonNull::new(region.as_mut_ptr().cast::<VirtIOHeader>())
            .ok_or(Error::WrongDevice)?;
        // 安全条件：调用者保证 region 的 MMIO 映射、完整长度与独占生命周期。
        let mut transport = unsafe { MmioTransport::new(header, region.len())? };
        // 旧布局或非 GPU 设备无法使用本驱动。两条队列各需容纳一对描述符。
        if transport.device_type() != DeviceType::GPU || transport.requires_legacy_layout() {
            return Err(Error::WrongDevice);
        }
        if transport.max_queue_size(0) < QUEUE_SIZE as u32
            || transport.max_queue_size(1) < QUEUE_SIZE as u32
        {
            return Err(Error::QueueTooSmall);
        }

        // negotiated 是双方接受的特性集合。缺少 VERSION_1 时标记设备失败。
        let negotiated = transport.begin_init(GpuFeatures::all());
        if !negotiated.contains(GpuFeatures::VERSION_1) {
            transport.set_status(virtio_drivers::transport::DeviceStatus::FAILED);
            return Err(Error::Device);
        }
        // control 和 cursor 分别对应协议队列 0 和 1，通知和间接描述符按协商启用。
        let control = VirtQueue::<H, QUEUE_SIZE>::new(
            &mut transport,
            0,
            negotiated.contains(GpuFeatures::RING_INDIRECT_DESC),
            negotiated.contains(GpuFeatures::RING_EVENT_IDX),
        ).map_err(|_| Error::Device)?;
        let cursor = VirtQueue::<H, QUEUE_SIZE>::new(
            &mut transport,
            1,
            negotiated.contains(GpuFeatures::RING_INDIRECT_DESC),
            negotiated.contains(GpuFeatures::RING_EVENT_IDX),
        ).map_err(|_| Error::Device)?;
        transport.finish_init();

        // this 接管 transport 和队列。第一个 fence 从非零编号 1 开始。
        let mut this = Self {
            transport: ManuallyDrop::new(transport),
            control: ManuallyDrop::new(control),
            cursor: ManuallyDrop::new(cursor),
            framebuffer: None,
            resource_ready: false,
            staged: None,
            next_fence: 1,
            failed: false,
            command: [0; 64],
            response: [0; 512],
            active: true,
        };
        // 两条队列已经由 this 持有。下面的探测出错时，会由它的 Drop 先尝试复位。
        this.submit(&header_bytes(0x0100, 0, 0))?;
        // GET_DISPLAY_INFO 给出宿主窗口建议尺寸，不能据此判断设备能创建的最大图像。
        // 例如调整窗口后可能报告 640×480。这里检查成功响应和输出 0 的启用状态。
        // 逻辑宽高仍由 prepare_frame 按 1280×720 的课程上限检查。
        // 0x1101 是显示信息响应。在 24 字节头和 16 字节矩形之后是 enabled。
        if read_u32(&this.response, 0) != 0x1101
            || read_u32(&this.response, 24 + 16) == 0
        {
            return Err(Error::CommandRejected { command: 0x0100, response: read_u32(&this.response, 0) });
        }
        Ok(this)
    }

    /// 为下一帧借出一段可写的私有 DMA 缓冲区。
    ///
    /// - `width`  每行 1 到 1280 个逻辑像素，含两端。
    /// - `height`  每帧 1 到 720 行，含两端。
    ///
    /// 成功返回紧排的 BGRA8888 切片，长度恰为 `width * height * 4` 字节。尺寸非法返回 `InvalidGeometry`。
    /// 分配失败保留之前可见的帧和会话。设备已失败时返回 `Device`。
    /// 首次成功分配后，驱动会复用同一块能容纳最大分辨率的连续内存。再次准备时，
    /// 新尺寸会替换之前暂存的尺寸，必须重新写满返回的切片。
    ///
    /// 写满所有像素后结束借用，再调用 [`Self::present_frame`]。不能让设备长期借用用户页。
    pub fn prepare_frame(&mut self, width: u32, height: u32) -> Result<&mut [u8], Error> {
        // 失败会话禁止继续写。只有非零且在课程上限内的逻辑尺寸才可成帧。
        if self.failed { return Err(Error::Device); }
        if width == 0 || height == 0 || width > MAX_FRAME_WIDTH || height > MAX_FRAME_HEIGHT {
            return Err(Error::InvalidGeometry);
        }
        // packed_bytes 使用逻辑宽高，每像素四字节，检查乘法后才构造切片。
        let packed_bytes = (width as usize).checked_mul(height as usize)
            .and_then(|pixels| pixels.checked_mul(4)).ok_or(Error::InvalidGeometry)?;
        if self.framebuffer.is_none() {
            // pages 按基础页向上取整。paddr、vaddr 分别是设备地址和 CPU 指针，零物理地址表示失败。
            let pages = FRAME_BYTES.checked_add(virtio_drivers::PAGE_SIZE - 1)
                .ok_or(Error::InvalidGeometry)? / virtio_drivers::PAGE_SIZE;
            let (paddr, vaddr) = H::dma_alloc(pages, BufferDirection::DriverToDevice);
            if paddr == 0 { return Err(Error::OutOfMemory); }
            self.framebuffer = Some((paddr, vaddr, pages));
        }
        // 第一次使用才创建固定最大尺寸的资源。创建和绑定命令都成功才能标记就绪。
        if !self.resource_ready {
            let (paddr, _, _) = self.framebuffer.expect("framebuffer allocated");
            if self.submit(&resource_create(FRAME_RESOURCE, MAX_FRAME_WIDTH, MAX_FRAME_HEIGHT))
                .and_then(|_| self.expect_ok_nodata(0x0101))
                .and_then(|_| self.submit(&resource_attach(paddr, FRAME_BYTES as u32)))
                .and_then(|_| self.expect_ok_nodata(0x0106)).is_err()
            {
                // 可能已经创建资源却未完成绑定。保留帧记录以便关闭时释放，不能重用同一编号继续提交。
                self.failed = true;
                return Err(Error::Device);
            }
            self.resource_ready = true;
        }
        self.staged = Some((width, height));
        // pointer 指向复用的帧存储，只把本次逻辑大小借给调用者。
        let (_, pointer, _) = self.framebuffer.expect("framebuffer retained");
        // 安全条件：Hal 分配了最大帧容量，本对象独占持有，当前未借给设备。
        Ok(unsafe { core::slice::from_raw_parts_mut(pointer.as_ptr(), packed_bytes) })
    }

    /// 提交已写好的私有帧，等设备返回与本帧编号匹配的完成响应。
    ///
    /// 先用 [`Self::prepare_frame`] 准备本帧，写满后结束切片借用。小于 16 的维度由驱动在设备端重复边缘像素补齐。
    ///
    /// 成功得到 [`FrameEvidence`]，其中保留原逻辑尺寸和本帧编号。未准备帧时返回 `InvalidGeometry`，设备失败时返回驱动错误。
    ///
    /// 本次准备只供一次提交。再次提交前重新准备帧。
    pub fn present_frame(&mut self) -> Result<FrameEvidence, Error> {
        if self.failed { return Err(Error::Device); }
        // staged 给出一次性宽高，缺失说明调用者尚未准备帧。
        let Some((width, height)) = self.staged.take() else { return Err(Error::InvalidGeometry); };
        let (_, pointer, _) = self.framebuffer.ok_or(Error::OutOfMemory)?;
        // 从最后一行开始把紧凑行展开到固定资源步长，避免覆盖尚未复制的源字节。
        // row_bytes 是紧密输入的一行字节数，stride 是最大设备资源的行跨度。
        let row_bytes = width as usize * 4;
        let stride = MAX_FRAME_WIDTH as usize * 4;
        for row in (0..height as usize).rev() {
            // 安全条件：prepare_frame 已限定源范围，完整 DMA 分配可容纳所有固定步长行。
            // 固定行距可能只比源行宽大几个字节，同一行的源区和目标区也会重叠，故用 copy。
            unsafe { core::ptr::copy(pointer.as_ptr().add(row * row_bytes), pointer.as_ptr().add(row * stride), row_bytes); }
        }
        // 课程允许逻辑 1x1 帧，但固定 QEMU 的 GPU 不接受小于 16x16 的 scanout。
        // 只在驱动私有缓冲内重复最后一列/行扩展，不越界读取原始紧凑快照。
        let scanout_width = width.max(MIN_SCANOUT_DIMENSION);
        let scanout_height = height.max(MIN_SCANOUT_DIMENSION);
        for row in 0..height as usize {
            // edge 指向第 row 行最后一个已写像素，column 遍历须填充的列。
            let edge = row * stride + (width as usize - 1) * 4;
            for column in width as usize..scanout_width as usize {
                // 安全条件：两个偏移都位于固定的最大 DMA 缓冲内，边缘像素已完成行展开。
                unsafe { core::ptr::copy_nonoverlapping(pointer.as_ptr().add(edge),
                    pointer.as_ptr().add(row * stride + column * 4), 4); }
            }
        }
        for row in height as usize..scanout_height as usize {
            // 安全条件：height 非零，最后一行有效；源/目标行互不重叠且均在最大缓冲内。
            unsafe { core::ptr::copy_nonoverlapping(
                pointer.as_ptr().add((height as usize - 1) * stride),
                pointer.as_ptr().add(row * stride), scanout_width as usize * 4); }
        }
        // 先完成行展开和边缘填充，再发布上传和刷新请求。
        core::sync::atomic::fence(Ordering::Release);
        // fence_id 标识本次刷新。result 串联选择输出、上传和刷新命令的结果。
        let fence_id = self.next_fence;
        let result = self.submit(&set_scanout(FRAME_RESOURCE, scanout_width, scanout_height))
            .and_then(|_| self.expect_ok_nodata(0x0103))
            .and_then(|_| self.submit(&transfer(FRAME_RESOURCE, scanout_width, scanout_height)))
            .and_then(|_| self.expect_ok_nodata(0x0105))
            .and_then(|_| self.submit(&flush_fenced(FRAME_RESOURCE, scanout_width, scanout_height, fence_id)))
            .and_then(|_| {
                // 响应头偏移 0、4、8 依次是类型、标志、编号。三项都匹配才确认完成。
                if read_u32(&self.response, 0) == 0x1100
                    && read_u32(&self.response, 4) & 1 != 0
                    && read_u64(&self.response, 8) == fence_id {
                    Ok(())
                } else {
                    Err(Error::FlushRejected { response: read_u32(&self.response, 0),
                        flags: read_u32(&self.response, 4), fence_id: read_u64(&self.response, 8) })
                }
            });
        // 任一步失败都阻止后续帧。成功才推进序号，回绕时跳过零。
        if result.is_err() { self.failed = true; }
        result?;
        self.next_fence = self.next_fence.wrapping_add(1).max(1);
        Ok(FrameEvidence { width, height, fence_id })
    }

    /// 在当前会话显示一张红、绿、蓝、白四象限测试图，并等待刷新完成。
    /// 成功返回每边 64 像素的逻辑尺寸和设备确认的编号。分配或协议失败时直接返回对应错误。
    pub fn show_test_frame(&mut self) -> Result<FrameEvidence, Error> {
        let frame = self.prepare_frame(64, 64)?;
        // 四象限图是固定的公开测试图；任意用户帧通过 prepare_frame/present_frame。
        paint_quadrants(frame, 64, 64);
        self.present_frame()
    }

    /// 核对无载荷成功响应 0x1100。出错时同时记录请求号 `command` 和实际响应号，便于定位出错步骤。
    /// 收到成功响应时返回 `Ok(())`，其余响应以 `CommandRejected` 返回，不在这里读取额外载荷。
    fn expect_ok_nodata(&self, command: u32) -> Result<(), Error> {
        // 响应头的前四字节是结果类型。无载荷也要检查这个字段。
        let response = read_u32(&self.response, 0);
        if response == 0x1100 { Ok(()) } else { Err(Error::CommandRejected { command, response }) }
    }

    /// 通过控制队列提交 `command`，在设备交回描述符链之前一直保持输入和输出缓冲有效。
    /// 输入是完整的小端请求字节。成功只表示传输已经完成，调用者还要核对具体命令的响应类型。
    /// 请求为空或超过 64 字节时返回 `Device`。发布或回收描述符链失败返回 `Queue`。
    /// 命令等待没有复位轮询的次数上限，设备没有交回链时不能提前复用共享缓冲区。
    fn submit(&mut self, command: &[u8]) -> Result<(), Error> {
        // 长度为零或超过私有命令区时无法构造有效描述符。
        if command.is_empty() || command.len() > self.command.len() {
            return Err(Error::Device);
        }
        self.command.fill(0);
        self.command[..command.len()].copy_from_slice(command);
        // queue、response、transport 分别借用本次提交需要的三个独立字段。
        // 控制队列传入命令的只读区与响应的可写区。HAL 需要知道方向才能正确同步。
        let (queue, response, transport) = (
            &mut self.control,
            &mut self.response,
            &mut self.transport,
        );
        // inputs、outputs 从设备角度分别可读、可写。token 绑定本次描述符链。
        let inputs = [&self.command[..command.len()]];
        let mut outputs = [&mut response[..]];
        // 安全条件：匹配 used 条目回收或 Drop 完成复位之前，命令和响应缓冲保持活跃且不改写。
        let token = unsafe { queue.add(&inputs, &mut outputs) }.map_err(|_| Error::Queue)?;
        // 只有协商的通知规则要求时才通知控制队列 0。
        if queue.should_notify() { transport.notify(0); }
        // 设备异步处理请求。轮询次数既不能证明请求完成，也不能换算成固定时长。
        // 设备尚未交回描述符链时，保留 DMA 借用并继续等待。
        while !queue.can_pop() {
            H::poll_yield();
        }
        // 安全条件：已有used，缓冲仍是add时同一组活跃、独占借用的内存。
        unsafe { queue.pop_used(token, &inputs, &mut outputs) }.map_err(|_| Error::Queue)?;
        Ok(())
    }
}

impl<H: PollPlatform> VirtioGpu<'_, H> {
    /// 停止继续提交，确认设备不再借用 DMA 页后关闭当前驱动。
    /// 已关闭时直接返回 `Ok(())`。重新读取状态和队列都确认停止时释放资源并返回成功。
    /// 任一等待达到上限会返回 `Timeout`，保留队列和像素存储，阻止继续准备或提交图像。
    pub fn shutdown(&mut self) -> Result<(), Error> {
        // 已完成关闭时无需再访问 transport。否则先关闭新帧操作，申请设备复位。
        if !self.active { return Ok(()); }
        self.failed = true;
        let transport = &mut *self.transport;
        transport.set_status(virtio_drivers::transport::DeviceStatus::empty());
        // reset_ack 只在读回空状态后成立。超时保留可能仍被设备访问的内存。
        let mut reset_ack = false;
        for _ in 0..POLL_LIMIT {
            if transport.get_status().is_empty() {
                reset_ack = true;
                break;
            }
            H::poll_yield();
        }
        if !reset_ack {
            return Err(Error::Timeout);
        }

        // 清除设备端队列配置以后还要读回验证，不能仅凭写寄存器就释放队列页。
        transport.queue_unset(0);
        transport.queue_unset(1);
        // 还须确认控制与光标队列均停止。任一仍在工作就继续等，超时返回错误。
        for _ in 0..POLL_LIMIT {
            if !transport.queue_used(0) && !transport.queue_used(1) {
                // 安全条件：读回 Status=0 且两条 QueueReady 清零，设备 DMA 引用结束后才回收。
                unsafe {
                    ManuallyDrop::drop(&mut self.control);
                    ManuallyDrop::drop(&mut self.cursor);
                }
                // 有帧分配才回收，所用 paddr、vaddr、pages 与原分配一一对应。
                if let Some((paddr, vaddr, pages)) = self.framebuffer.take() {
                    // 安全条件：仅在复位确认和队列撤销后，向原来的 Hal 释放同一份分配。
                    unsafe { H::dma_dealloc(paddr, vaddr, pages) };
                }
                // 安全条件：队列撤销后不再访问 transport。
                unsafe { ManuallyDrop::drop(&mut self.transport) };
                self.active = false;
                return Ok(());
            }
            H::poll_yield();
        }
        Err(Error::Timeout)
    }
}

impl<H: PollPlatform> Drop for VirtioGpu<'_, H> {
    /// 沿用显式关闭逻辑，未能确认复位时保留设备仍可能访问的 DMA 存储。
    /// `Drop` 无法向调用者报告失败。要判断设备是否安全停止，应在释放对象前显式调用 `shutdown`。
    fn drop(&mut self) {
        // 显式关闭成功后再次调用会直接返回。无法确认停止时 ManuallyDrop 阻止自动回收队列。
        let _ = self.shutdown();
    }
}


/// 按设备协议排列的 24 字节控制头。二维请求把渲染上下文和保留字段都写成零。
#[repr(C)]
#[derive(Clone, Copy, Immutable, IntoBytes, KnownLayout)]
struct Header {
    /// 请求命令或响应的协议编号。
    kind: u32,
    /// 请求/响应标志位，第 0 位选择 fence。
    flags: u32,
    /// 用于匹配设备完成记录的 64 位编号。
    fence: u64,
    /// 渲染上下文 ID，二维路径填零。
    context: u32,
    /// 协议头保留区，构造时填零。
    padding: u32
}

/// 屏幕矩形，x、y 是左上角像素坐标，width、height 是像素数。
#[repr(C)]
#[derive(Clone, Copy, Immutable, IntoBytes, KnownLayout)]
struct Rect {
    /// 矩形左上角的横坐标。
    x: u32,
    /// 矩形左上角的纵坐标。
    y: u32,
    /// 矩形宽度，以像素计。
    width: u32,
    /// 矩形高度，以像素计。
    height: u32
}

/// 创建命令把控制头、资源编号、像素格式及宽高编码成 40 字节。
#[repr(C)]
#[derive(Clone, Copy, Immutable, IntoBytes, KnownLayout)]
struct Create2d {
    /// 携带创建类型的公共命令头。
    header: Header,
    /// 待创建资源的非零编号。
    resource: u32,
    /// 设备端像素编码。
    format: u32,
    /// 资源的像素宽度。
    width: u32,
    /// 资源的像素高度。
    height: u32
}

/// 绑定命令用资源 ID 和 entries 指明条目数，随后是连续区间的设备地址、字节长度和填充。
#[repr(C)]
#[derive(Clone, Copy, Immutable, IntoBytes, KnownLayout)]
struct AttachBacking {
    /// 携带绑定类型的公共命令头。
    header: Header,
    /// 接收后备内存的资源号。
    resource: u32,
    /// 紧随描述的内存区间数，本实现为一段。
    entries: u32,
    /// 后备内存段的设备地址。
    address: u64,
    /// 内存段的字节长度。
    length: u32,
    /// 协议保留字段，构造时填零。
    padding: u32
}

/// 将 resource 的 rect 区域连接到 scanout 编号指定的输出。
#[repr(C)]
#[derive(Clone, Copy, Immutable, IntoBytes, KnownLayout)]
struct SetScanout {
    /// 携带输出选择类型的命令头。
    header: Header,
    /// 被选资源中的显示矩形。
    rect: Rect,
    /// 目标输出编号。
    scanout: u32,
    /// 用来扫描显示的资源编号。
    resource: u32
}

/// 上传命令把后备内存的起始偏移对应到资源内的矩形，固定行距由已创建资源的宽度决定。
#[repr(C)]
#[derive(Clone, Copy, Immutable, IntoBytes, KnownLayout)]
struct TransferFlush {
    /// 标识向宿主传输的命令头。
    header: Header,
    /// 待传输的资源矩形。
    rect: Rect,
    /// 相对于后备内存首字节的偏移，当前实现从帧首读取。
    offset: u64,
    /// 接收像素的资源编号。
    resource: u32,
    /// 协议保留字段，构造时填零。
    padding: u32
}
/// 刷新 resource 的 rect 区域，尾部填充满足协议布局。
#[repr(C)]
#[derive(Clone, Copy, Immutable, IntoBytes, KnownLayout)]
struct ResourceFlush {
    /// 携带刷新类型和可选 fence 的命令头。
    header: Header,
    /// 要刷新的资源矩形。
    rect: Rect,
    /// 本次刷新针对的资源编号。
    resource: u32,
    /// 协议保留字段，构造时填零。
    padding: u32
}

/// 编码由 kind、flags、fence 指定的 24 字节二维控制头。
/// `kind` 是命令编号，`flags` 选择是否要求回显，`fence` 是需要匹配的完成编号。
/// 返回按固定 RV64 小端布局排列的头部。查询显示信息时，整条请求只需这 24 字节。
fn header_bytes(kind: u32, flags: u32, fence: u64) -> [u8; 24] {
    // 二维命令不需要渲染上下文。结构按 C 布局排列，所有字段连同填充都显式赋值。
    Header { kind, flags, fence, context: 0, padding: 0 }.as_bytes().try_into().unwrap()
}
/// 编码 0x101 资源创建命令，格式编号 1 表示 BGRA8888。
/// `resource` 是尚未占用的非零编号，`width` 和 `height` 是整项资源的像素宽高。
/// 返回 40 字节请求，实际显示的矩形可以比资源小。
fn resource_create(resource: u32, width: u32, height: u32) -> [u8; 40] {
    // 创建时一次选定最大宽高。后续帧改变显示范围即可复用同一资源。
    Create2d { header: Header { kind: 0x101, flags: 0, fence: 0, context: 0, padding: 0 },
        resource, format: 1, width, height }.as_bytes().try_into().unwrap()
}
/// 编码 0x106 绑定命令，本实现只用一段连续的后备内存。
/// `address` 是设备可见的物理起点，`length` 是从这里开始可访问的字节数。
/// 返回 48 字节请求，绑定到首次准备时创建的固定资源。
fn resource_attach(address: u64, length: u32) -> [u8; 48] {
    // 整块像素存储在物理地址上连续，条目数只需 1，紧接着放起点和长度。
    AttachBacking { header: Header { kind: 0x106, flags: 0, fence: 0, context: 0, padding: 0 },
        resource: FRAME_RESOURCE, entries: 1, address, length, padding: 0 }
        .as_bytes().try_into().unwrap()
}
/// 编码 0x103 设置输出命令，平台使用输出 0 和起点为零的矩形。
/// `resource` 标识设备端图像，`width` 和 `height` 是补齐后要显示的像素宽高。
/// 返回 48 字节请求。改变这个矩形即可改变显示尺寸，无需重新分配整块帧存储。
fn set_scanout(resource: u32, width: u32, height: u32) -> [u8; 48] {
    // 只改变输出 0 选中的矩形。x、y 均为零，从资源的第一个像素开始。
    SetScanout { header: Header { kind: 0x103, flags: 0, fence: 0, context: 0, padding: 0 },
        rect: Rect { x: 0, y: 0, width, height }, scanout: 0, resource }
        .as_bytes().try_into().unwrap()
}
/// 编码 0x105 传输命令，从后备内存偏移零上传整幅图。
/// 将固定资源 `resource` 左上角的 `width` 列、`height` 行作为上传范围，返回 56 字节请求。
/// 两个维度均按像素计。上传和刷新分开提交，设备收到上传命令后才从后备内存读取新像素。
fn transfer(resource: u32, width: u32, height: u32) -> [u8; 56] {
    // 后备内存已按资源的固定行距展开，从偏移零读起即可对齐每一行。
    TransferFlush { header: Header { kind: 0x105, flags: 0, fence: 0, context: 0, padding: 0 },
        rect: Rect { x: 0, y: 0, width, height }, offset: 0, resource, padding: 0 }
        .as_bytes().try_into().unwrap()
}
/// 编码 0x104 刷新命令，flags 第 0 位要求设备回显 fence。
/// 刷新资源 `resource` 左上角的 `width` 列和 `height` 行，返回 48 字节请求。
/// `fence` 是本帧的非零编号。设备返回相同编号，才能把完成结果交给调用者。
fn flush_fenced(resource: u32, width: u32, height: u32, fence: u64) -> [u8; 48] {
    // 只在这一条刷新请求上置 FENCE 位。响应的类型、标志和编号都要核对。
    ResourceFlush { header: Header { kind: 0x104, flags: 1, fence, context: 0, padding: 0 },
        rect: Rect { x: 0, y: 0, width, height }, resource, padding: 0 }
        .as_bytes().try_into().unwrap()
}

/// 用红绿蓝白四象限填满 width 乘 height 的测试缓冲。
/// `frame` 是可独占写入的紧排 BGRA 切片，长度为 `width * height * 4` 字节。
/// 两个尺寸按像素计，调用者先保证长度乘法不会溢出。这里只写像素，由调用者继续提交。
fn paint_quadrants(frame: &mut [u8], width: u32, height: u32) {
    debug_assert_eq!(frame.len(), (width * height * 4) as usize);
    for y in 0..height {
        for x in 0..width {
            // color 由 x、y 所在的半区决定。BGRA 分量的满量程为 255。
            let color = match (x < width / 2, y < height / 2) {
                (true, true) => [0, 0, 255, 255],
                (false, true) => [0, 255, 0, 255],
                (true, false) => [255, 0, 0, 255],
                (false, false) => [255, 255, 255, 255],
            };
            // offset 将行列转换成线性字节位置，每个像素跨 4 字节。
            let offset = ((y * width + x) * 4) as usize;
            frame[offset..offset + 4].copy_from_slice(&color);
        }
    }
    // 先排序帧缓冲写入，再让描述符把资源地址发布给设备。
    core::sync::atomic::fence(Ordering::Release);
}

/// 从已知长度的响应 bytes 中读取自 offset 开始的四个小端字节。
/// 返回 `u32`。调用者已知 `bytes` 的固定布局，须保证 `offset` 起至少还有四个字节。
fn read_u32(bytes: &[u8], offset: usize) -> u32 {
    // 先复制成四字节数组。这样即使起点没有按 4 字节对齐，也能读出字段。
    u32::from_le_bytes(bytes[offset..offset + 4].try_into().unwrap())
}
/// 从已知长度的响应 bytes 中读取自 offset 开始的八个小端字节。
/// 返回 `u64` 完成编号。调用者须确保从 `bytes` 的字节偏移 `offset` 起仍有八个字节。
fn read_u64(bytes: &[u8], offset: usize) -> u64 {
    // 切片长度固定为 8，转成定长数组后按低字节在前的顺序组合。
    u64::from_le_bytes(bytes[offset..offset + 8].try_into().unwrap())
}

/// 从设备树的 offset 读取大端 32 位数，无法容纳完整四字节即报错。
/// `bytes` 可为整个设备树或一个属性值，`offset` 以当前切片为起点。
/// 成功返回四字节合成的数值，末端回绕或切片过短返回 `InvalidFdt`。
fn be32(bytes: &[u8], offset: usize) -> Result<u32, Error> {
    // 设备树里的整数采用大端序。先检查末端计算，再由 get 核对切片上界。
    let end = offset.checked_add(4).ok_or(Error::InvalidFdt)?;
    Ok(u32::from_be_bytes(bytes.get(offset..end).ok_or(Error::InvalidFdt)?
        .try_into().map_err(|_| Error::InvalidFdt)?))
}

/// 按高位在前的顺序，把设备树中相邻的大端单元合成一个地址或长度。
/// 从 `bytes` 的字节偏移 `offset` 开始解析。调用者把 `cells` 限制在 0 到 2。
/// 成功返回合成的 64 位整数，零个单元返回 0。字段不完整或偏移相加溢出返回 `InvalidFdt`。
fn be_cells(bytes: &[u8], offset: usize, cells: usize) -> Result<u64, Error> {
    let mut value = 0u64;
    // 有两个单元时第一项是高 32 位，第二项是低 32 位。只有一项时它直接给出数值。
    for index in 0..cells {
        value = value.checked_shl(32).ok_or(Error::InvalidFdt)?
            | u64::from(be32(bytes, offset.checked_add(index * 4).ok_or(Error::InvalidFdt)?)?);
    }
    Ok(value)
}

/// 向上对齐到 FDT 所需的 4 字节边界，溢出返回 None。
/// `value` 是刚越过名称或属性内容的位置。成功时返回跳过填充后的字节偏移，已经对齐则保持原值。
fn align4(value: usize) -> Option<usize> {
    // 先加 3，再把最低两位清零。例如偏移 5 到 8 都落在 8。加法溢出时跳过 map。
    value.checked_add(3).map(|n| n & !3)
}
