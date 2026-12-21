//! 先读文件头和程序头，记下真正要装的段。此时还没有申请用户页。
//!
//! 例如文件提供 5000 字节，而段在内存中占 6000 字节。段从页首开始，装入时要两张页。
//! 第一页从文件复制 4096 字节，第二页只复制 904 字节，其余字节都为零。
//! 判断入口时只算前 5000 字节，判断与下一段是否重叠则要算满两张页。

use crate::abi;
use crate::physical_pages::PAGE_SIZE;
use crate::sv39::{self, Permissions};
use alloc::vec::Vec;

/// ELF64 文件头的长度，按字节计。文件至少有这么长才可以读取固定偏移的字段。
const ELF_HEADER: usize = 64;
/// 一个 ELF64 程序头占用的字节数，同时也是遍历程序头表的步长。
const PROGRAM_HEADER: usize = 56;
/// 文件中全部程序头的数量上限，包含不需要装载的描述项。
const MAX_HEADERS: usize = 16;
/// 空表项，遍历时跳过。
const PT_NULL: u32 = 0;
/// 需要占用用户内存的段，有一部分初值可能要从文件复制。
const PT_LOAD: u32 = 1;
/// 描述程序头表本身，内核无需为这项描述另建映射。
const PT_PHDR: u32 = 6;
/// GNU 栈属性说明。本内核按课程约定建立不可执行的读写栈，跳过此项。
const PT_GNU_STACK: u32 = 0x6474_e551;

/// 文件不符合本内核可装载的 ELF 子集。解析失败不会留下半个可用映像。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Error;

/// offset 和 file_size 描述文件里的字节。va 到 page_end 是实际要映射的整页范围。
pub struct Segment {
    /// 段的文件数据距文件开头的字节数，对应 p_offset。
    pub offset: usize,
    /// 文件提供的初值字节数，对应 p_filesz。为零时整个段都靠零页初始化。
    pub file_size: usize,
    /// 此段的第一个用户虚拟地址，对应 p_vaddr，须按页对齐。
    pub va: usize,
    /// 内存范围末端向上取整后的虚拟地址。映射到它前面为止，不包含这一页。
    pub page_end: usize,
    /// 已从 ELF 标志转换到硬件位号的权限。装入时另加 U 位。
    pub permissions: Permissions,
}

/// 经校验的映像描述，只保留入口和装载计划。实际字节仍由调用方提供。
pub struct Image {
    /// 第一条指令的用户虚拟地址，按两字节对齐，落在可执行段的文件数据内。
    pub entry: usize,
    /// 按虚拟地址递增排列且不共用页的非空段列表。最高段的页末可用作初始堆尾。
    pub loads: Vec<Segment>,
}

/// 从 `b` 的字节偏移 `offset` 读出小端 16 位无符号值，调用者先保证有两个可读字节。
/// 文件起点可以不对齐，先按字节切片再转换。范围不完整会触发 panic。
fn u16_at(b: &[u8], offset: usize) -> u16 {
    // 先截出两个连续字节再按小端解码，文件缓冲区本身无需半字对齐。
    u16::from_le_bytes(b[offset..offset + 2].try_into().unwrap())
}
/// 从已检查的头部 `b` 的字节偏移 `offset` 读出小端 32 位无符号值。
/// 调用者须保证还有四个字节，否则切片会越界。
fn u32_at(b: &[u8], offset: usize) -> u32 {
    // 按文件偏移取四个字节，固定长度数组让解码器知道这是一个完整的 32 位字段。
    u32::from_le_bytes(b[offset..offset + 4].try_into().unwrap())
}
/// 从 `b` 的字节偏移 `offset` 取出小端 64 位字段，返回 RV64 上等宽的 `usize`。
/// 调用者须确认八个字节都在当前头部内，才能按固定长度切片。
fn word_at(b: &[u8], offset: usize) -> usize {
    // 这里处理 ELF64。在本实验的 RV64 目标上，usize 也有 64 位。
    u64::from_le_bytes(b[offset..offset + 8].try_into().unwrap()) as usize
}

/// 检查完整的 PT_LOAD 程序头 `header`，其中的文件区间用整个文件的字节数 `size` 限制。
/// 成功返回按页表示的 `Segment`。权限、大小、对齐或地址范围不合要求时返回 `Error`。
fn read_segment(header: &[u8], size: usize) -> Result<Segment, Error> {
    // ELF 把 R 放在第 2 位、X 放在第 0 位，不能照抄到 PTE。
    let permissions = match u32_at(header, 4) {
        4 => Permissions::READ,
        5 => Permissions::READ_EXECUTE,
        6 => Permissions::READ_WRITE,
        _ => return Err(Error),
    };
    // 按 ELF64 字段偏移取值。只读用户虚拟地址，目标物理页留给内核分配。
    let offset = word_at(header, 8);
    let va = word_at(header, 16);
    let file_size = word_at(header, 32);
    let memory_size = word_at(header, 40);
    let align = word_at(header, 48);

    // 核对两个不同的末端。文件可以不提供数据，内存里的段却不能是空的。
    if file_size > memory_size
        || memory_size == 0
        || offset.checked_add(file_size).ok_or(Error)? > size
    {
        return Err(Error);
    }
    // 用内存长度而非文件长度计算用户区间，确保 BSS 也在栈下保护页之前。
    let end = va.checked_add(memory_size).ok_or(Error)?;
    if va < sv39::USER_START || end > abi::BRK_MAXIMUM as usize || va % PAGE_SIZE != 0 {
        return Err(Error);
    }
    // p_align 为 0 或 1 时无额外约束。更大时必须是二的幂，且两个起点对它取余相同。
    if align > 1 && (!align.is_power_of_two() || va % align != offset % align) {
        return Err(Error);
    }

    // 整个段都在栈下保护页之前。最后一页的空余部分同样不能盖住时钟和串口。
    let page_end = end.div_ceil(PAGE_SIZE) * PAGE_SIZE;
    if sv39::DEVICE_PAGES
        .iter()
        .any(|pa| (va..page_end).contains(pa))
    {
        return Err(Error);
    }
    Ok(Segment {
        offset,
        file_size,
        va,
        page_end,
        permissions,
    })
}

/// 只装载 PT_LOAD。程序头表可以包含另外三种已知的描述项。
/// `file` 包含整个待装入文件。仅接受本课支持的 RV64 小端可执行文件。
/// 成功返回 `Image`，失败返回 `Error`，此时还没有分配任何用户页。
pub fn parse(file: &[u8]) -> Result<Image, Error> {
    // 先保证能读完整个头。前七字节检查魔数、位宽、端序和版本，随后核对 ET_EXEC、RISC-V 及头长度。
    if file.len() < ELF_HEADER
        || file[..7] != *b"\x7fELF\x02\x01\x01"
        || u16_at(file, 16) != 2
        || u16_at(file, 18) != 243
        || u32_at(file, 20) != 1
        || u16_at(file, 52) as usize != ELF_HEADER
        || u16_at(file, 54) as usize != PROGRAM_HEADER
    {
        return Err(Error);
    }

    let entry = word_at(file, 24);
    let start = word_at(file, 32);
    let count = u16_at(file, 56) as usize;
    if !(1..=MAX_HEADERS).contains(&count) || start < ELF_HEADER {
        return Err(Error);
    }
    // 数量已经限制在 1 到 16，乘法不会溢出。还要确认加法没有回绕、完整的表落在文件内。
    let end = start.checked_add(count * PROGRAM_HEADER).ok_or(Error)?;
    let headers = file.get(start..end).ok_or(Error)?;

    let mut loads: Vec<Segment> = Vec::new();
    for header in headers.chunks_exact(PROGRAM_HEADER) {
        // 未知的程序头可能要求本内核不支持的装载步骤，只跳过明确可以忽略的三类。
        match u32_at(header, 0) {
            PT_NULL | PT_PHDR | PT_GNU_STACK => continue,
            PT_LOAD => {}
            _ => return Err(Error),
        }
        let segment = read_segment(header, file.len())?;
        // 已收下的各段非空，按地址递增。只需与前一个段比较。
        if loads.last().is_some_and(|prev| prev.page_end > segment.va) {
            return Err(Error);
        }
        loads.push(segment);
    }

    // 每个段的文件字节数不大于内存大小。入口落入 RX 页的补零区仍然不合格。
    let in_code = loads.iter().any(|s| {
        s.permissions == Permissions::READ_EXECUTE && (s.va..s.va + s.file_size).contains(&entry)
    });
    // 入口至少按两字节对齐。若没有任何可执行段，any 的结果也一定为 false。
    if entry % 2 != 0 || !in_code {
        return Err(Error);
    }
    Ok(Image { entry, loads })
}
