//! 固定平台有八个 Virtio 窗口。映射顺序由地址决定，设备类型到运行时再读。
use core::arch::asm;
use crate::runtime::KernelCell;

/// 内核高地址别名和物理地址之间的字节差，用来还原静态页表所在的物理页。
const OFFSET: usize = 0xffff_ffbf_8000_0000;
/// 第一个设备窗口的内核虚拟地址。驱动在这里读写寄存器。
const WINDOW: usize = 0xffff_ffc0_8000_0000;
/// 总线上第一个 Virtio 窗口的物理起点。相邻窗口相隔 4096 字节。
const FIRST: usize = 0x1000_1000;
/// QEMU 预留的窗口数，包含没有接入设备的空窗口。
const COUNT: usize = 8;
/// 取虚拟地址第 38 至 30 位，得到根项下标 258。其余两级从下标 0 开始。
const ROOT_SLOT: usize = (WINDOW >> 30) & 0x1ff;

/// Sv39 的一张页表。512 个八字节项正好占一页，页号编码要求起点按 4096 字节对齐。
#[repr(align(4096))]
struct Table([usize; 512]);

/// 中间级页表。第 0 项连接叶表，其他区域保持无效。只在单核启动时写入。
static mut L1: Table = Table([0; 512]);
/// 最下一级的叶表，前八项逐页映射总线。两张表都静态分配，不占普通页池。
static mut L0: Table = Table([0; 512]);
/// 写好根项并刷新地址翻译后才为真，避免驱动过早访问设备。
static READY: KernelCell<bool> = KernelCell::new(false);

unsafe extern "C" {
    /// 链接脚本给出的启动根页表首地址。符号只标位置，不能把首字节当作指针值。
    static __boot_page_tables_start: u8;
}

/// 把页对齐的内核静态表地址 `va` 编成非叶项。减偏移后取物理页号，
/// 把它放到第 10 位起，只置 V 位，处理器就会继续向下查表。
fn pointer(va: usize) -> usize {
    // 去掉 12 位页内偏移，页号左移 10 位，低位只留 V。
    (va.wrapping_sub(OFFSET) >> 12 << 10) | 1
}

/// 单核启动时给内核映射总线，设备队列等到启动驱动时再分配。
/// 已建好可重复调用。若根项已被占用，保留原项并返回错误说明。
pub fn discover() -> Result<(), &'static str> {
    if READY.with(|ready| *ready) {
        return Ok(());
    }
    unsafe {
        // 启动核尚未把根项复制给任务。先检查根项，避免覆盖一整棵已有的子树。
        let root = &raw const __boot_page_tables_start as *mut usize;
        if root.add(ROOT_SLOT).read_volatile() != 0 {
            return Err("启动根的第 258 项已经在用");
        }
        for i in 0..COUNT {
            let pa = FIRST + i * 4096;
            // V、R、W、A、D。没有 U 和 X。
            (*(&raw mut L0.0))[i] = (pa >> 12 << 10) | 0xc7;
        }
        // 先连好下层，再更新根。刷新地址翻译，避免继续使用旧的查表结果。
        (*(&raw mut L1.0))[0] = pointer((&raw mut L0.0) as usize);
        root.add(ROOT_SLOT)
            .write_volatile(pointer((&raw mut L1.0) as usize));
        asm!("sfence.vma zero, zero", options(nostack));
    }
    READY.with(|ready| *ready = true);
    Ok(())
}

/// 按地址次序返回 DeviceID 等于 `id` 的窗口虚拟地址，未建立映射时序列为空。
/// 每次取下一项才读取设备。键盘和指针设备都是 18，还得检查键位。
pub fn matching(id: u32) -> impl Iterator<Item = usize> {
    let n = if READY.with(|ready| *ready) { COUNT } else { 0 };
    (0..n).map(|i| WINDOW + 4096 * i).filter(move |address| {
        // 这三个寄存器的偏移分别为 0、4、8。指针每加一就前进四个字节。
        let raw = *address as *const u32;
        unsafe {
            // 依次读 Virtio 标识、传输版本和设备号。寄存器的值必须从设备现读。
            raw.read_volatile() == 0x7472_6976
                && raw.add(1).read_volatile() == 2
                && raw.add(2).read_volatile() == id
        }
    })
}
