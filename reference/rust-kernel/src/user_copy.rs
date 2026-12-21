//! 先检查整个用户缓冲区，再分段复制。内核始终用高半区映射读写物理页。

use crate::{physical_pages as pages, sv39::{self, Space}};

/// 把无效的用户输入和检查通过后出现的内部异常分开，便于上层选择错误码。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 用户起点加字节数超出地址能表示的范围。
    Overflow,
    /// 越出用户区、缺页、权限不足，或物理页不属于这个空间。
    Fault,
    /// 检查通过后再次翻译或借页失败，违反复制期间映射稳定的约定。
    Internal,
}
impl Error {
    /// 将 `self` 转成系统调用使用的正错误号。溢出返回 `EOVERFLOW`，其余返回 `EFAULT`。
    /// 这里保留正号，由系统调用返回路径决定何时取负。
    pub fn errno(self) -> i64 {
        // 系统调用把复制失败视为用户地址不可访问，C 接口则会另行区分内部错误。
        match self {
            Self::Overflow => crate::abi::EOVERFLOW,
            _ => crate::abi::EFAULT,
        }
    }
}

/// 数值直接对应 PTE 的 R 和 W 位。读写方向从用户页一侧看。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Direction {
    /// 内核把用户字节读到内核缓冲区。用户叶项须置 U、R。
    ReadFromUser = 2,
    /// 内核把缓冲区写入用户页。用户叶项须置 U、W。
    WriteToUser = 4,
}

/// 不接触数据。确认范围不回绕，每一页都属于这个空间，而且都允许这次访问。
/// 在 `space` 内从用户虚拟地址 `ptr` 起检查 `length` 字节，`direction` 指定读或写。
/// 空区间直接成功，否则所有覆盖页都合格才返回 `Ok(())`。末端回绕返回 `Overflow`，
/// 范围、翻译、权限或归属不符返回 `Fault`，此时目的区仍保持原样。
pub fn validate(
    space: &Space,
    ptr: usize,
    length: usize,
    direction: Direction,
) -> Result<(), Error> {
    if length == 0 {
        return Ok(());
    }
    // end 指向区间之后的第一个字节。先检查加法，不能让回绕后的地址通过上界检查。
    let end = ptr.checked_add(length).ok_or(Error::Overflow)?;
    if ptr < sv39::USER_START || end > sv39::USER_END {
        return Err(Error::Fault);
    }

    // U 只说明用户能访问这张页。要往里写，还得看 W 位。
    let required = direction as u8;
    // 起点向下取整到页首。end 恰好对齐时，最后一次只查它前面的那页。
    for va in ((ptr & !4095)..end).step_by(pages::PAGE_SIZE) {
        let t = space
            .lookup_user(va)
            .map_err(|_| Error::Fault)?
            .ok_or(Error::Fault)?;
        if !t.user || t.permissions.bits() & required == 0 {
            return Err(Error::Fault);
        }
        // 查询的是页首，结果也对齐，可直接与物理页池的归属记录核对。
        pages::check_owner(t.physical, space.owner()).map_err(|_| Error::Fault)?;
    }
    Ok(())
}

/// 在 `space` 中按 `direction` 检查从 `ptr` 起的 `length` 字节，随后逐页调用 `action`。
/// 闭包收到当前用户页的一段以及已处理的字节数，按约定方向复制，不可重入页池。
/// 完成或长度为零返回 `Ok(())`。验证失败不调用闭包，验证后映射意外失效返回 `Internal`。
fn copy(
    space: &Space,
    ptr: usize,
    length: usize,
    direction: Direction,
    mut action: impl FnMut(&mut [u8], usize),
) -> Result<(), Error> {
    // 单核上一直留在这次内核调用里。时钟处理函数不会修改当前空间的映射。
    validate(space, ptr, length, direction)?;
    let mut done = 0;
    while done < length {
        let t = space
            .lookup_user(ptr + done)
            .map_err(|_| Error::Internal)?
            .ok_or(Error::Internal)?;

        // 从 0x20ffe 复制四个字节，第一轮只能复制两个，余下的要重新查表。
        let offset = t.physical % pages::PAGE_SIZE;
        let n = (length - done).min(pages::PAGE_SIZE - offset);
        // 先减去页内偏移借到整页，只让闭包看到本轮涉及的那一段。
        pages::with_owned(t.physical - offset, space.owner(), |page| {
            action(&mut page[offset..offset + n], done)
        })
        .map_err(|_| Error::Internal)?;
        done += n;
    }
    Ok(())
}

/// 读用户页，写入内核的 out。
/// 从 `space` 的用户地址 `ptr` 读取 `out.len()` 个字节。全部复制完返回 `Ok(())`。
/// 长度为零不查地址。范围或权限验证失败时返回错误，保留整个 `out`。
pub fn copy_in(space: &Space, ptr: usize, out: &mut [u8]) -> Result<(), Error> {
    copy(
        space,
        ptr,
        out.len(),
        Direction::ReadFromUser,
        |page, offset| {
            // offset 是内核缓冲区的累计偏移。page 已经切到了用户页内正确的位置。
            out[offset..offset + page.len()].copy_from_slice(page);
        },
    )
}

/// 读内核的 input，写进用户页。
/// 从 `space` 的用户地址 `ptr` 开始写入 `input` 的全部字节，完成返回 `Ok(())`。
/// 空切片不查地址。范围或权限验证失败时返回错误，保留整个用户目的区。
pub fn copy_out(space: &Space, ptr: usize, input: &[u8]) -> Result<(), Error> {
    copy(
        space,
        ptr,
        input.len(),
        Direction::WriteToUser,
        |page, offset| {
            // 用户页和内核切片的起点可以不同，本轮两边只复制同样长的一段。
            page.copy_from_slice(&input[offset..offset + page.len()]);
        },
    )
}
