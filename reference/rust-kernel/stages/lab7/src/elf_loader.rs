//! 按 elf_validate 给出的段表逐页复制，再放用户栈。用户从未得到写代码页的权限。

use crate::argv_stack;
use crate::elf_validate::{self, Image};
use crate::physical_pages as pages;
use crate::sv39::{self, Permissions};
use crate::user_brk::UserHeap;
use crate::user_copy;
use alloc::boxed::Box;

/// 栈中最低一张可写页的用户虚拟起点，栈下的保护页不计入。
const STACK_LOW: usize = argv_stack::STACK_LOW;
/// 预留给栈的用户地址上界，入口栈指针从这里向下安排。
const STACK_TOP: usize = argv_stack::STACK_TOP;
/// 需要映射的整页数。当前栈长 64 KiB，每页 4 KiB，共 16 页。
const STACK_PAGES: usize = (STACK_TOP - STACK_LOW) / pages::PAGE_SIZE;

/// 装载失败的环节。若回收未完成的空间也失败，优先向调用者报告回收错误。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 文件头、程序头或入口不符合可装载条件，保留解析器的错误。
    Elf(elf_validate::Error),
    /// 无法从映像确定堆起点，或参数内容、长度和栈帧大小不合约定。
    Arguments,
    /// 建立私有空间、装入段或分配栈页时的页表错误。
    Memory(sv39::Error),
    /// 把初始栈帧送入新空间时发生用户复制错误。
    Copy(user_copy::Error),
    /// 无法完整回收私有页表和数据页，不能把它当成一次普通的装载失败。
    Rollback,
}

/// 交给任务的私有地址空间和初始寄存器。Box 让空间对象在任务转移时仍有固定地址。
pub struct LoadedProgram {
    /// 任务独占的地址空间。回收前需要切走根，再调用 release 归还页池中的页。
    pub(crate) space: Box<sv39::Space>,
    /// 初始用户程序计数器，来自 ELF 的入口虚拟地址。
    pub entry: usize,
    /// 用户第一次执行时的栈指针，按 16 字节对齐，指向存有 argc 的字。
    pub initial_sp: usize,
    /// 已写进用户栈的参数个数，不含指针表末尾的空指针。
    pub argc: usize,
}

impl LoadedProgram {
    /// 按 `image` 给出的页范围和权限装入原文件 `file`，两者必须来自同一次校验。
    /// 成功返回 `Ok(())`。首个映射错误以 `Memory` 返回，先前装好的页仍归 `self`，
    /// 交给外层随整个未完成的地址空间统一释放。
    fn prepare_segments(&mut self, file: &[u8], image: &Image) -> Result<(), Error> {
        for segment in &image.loads {
            for va in (segment.va..segment.page_end).step_by(pages::PAGE_SIZE) {
                // 到了 BSS，整页都没有文件数据。saturating_sub 把差值留在 0。
                let within = va - segment.va;
                let n = segment
                    .file_size
                    .saturating_sub(within)
                    .min(pages::PAGE_SIZE);
                // 纯 BSS 页传空切片。即使文件已结束也不计算越界的文件下标。
                let source = if n == 0 {
                    &[]
                } else {
                    let offset = segment.offset + within;
                    &file[offset..offset + n]
                };
                // 文件尾不足一页时，只覆盖前 n 个字节，页内剩余字节沿用分配器留下的零。
                self.space
                    .map_new_page(va, segment.permissions, source)
                    .map_err(Error::Memory)?;
            }
        }
        Ok(())
    }

    /// 这段程序还未运行，或任务已经切回内核根。取走 self，保证不会接着用旧空间。
    /// 成功返回 `Ok(())`，包括描述对象在内的资源都已回收。无法释放私有页时返回 `Rollback`。
    /// 丢弃 `Box` 只会释放内核堆上的描述对象，所以必须先显式归还物理页。
    pub fn release(mut self) -> Result<(), Error> {
        // 程序持有自己的地址空间。回收失败时上报回滚错误，不把它误当成新的 ELF 格式错误。
        self.space.release_pages().map_err(|_| Error::Rollback)
    }
}

/// 将 `file` 中的 ELF 和按顺序给出的参数字节串 `args` 装进一个新空间，不切换当前根。
/// 成功返回拥有全部私有页的 `LoadedProgram`，调用者之后负责释放。
/// 校验失败不建空间。装入途中出错先回收，回收成功返回原错误，回收失败返回 `Rollback`。
pub fn load(file: &[u8], args: &[&[u8]]) -> Result<LoadedProgram, Error> {
    // 先核对文件、堆起点和参数，避免为不合法的输入创建任何页表。
    let image = elf_validate::parse(file).map_err(Error::Elf)?;
    let heap = UserHeap::from_image(&image).ok_or(Error::Arguments)?;
    let stack = argv_stack::Frame::prepare(args).map_err(|_| Error::Arguments)?;
    let space = sv39::Space::new(Some(heap)).map_err(Error::Memory)?;
    let mut pending = LoadedProgram {
        space,
        entry: image.entry,
        initial_sp: stack.sp,
        argc: args.len(),
    };
    // 装到一半出错，问号先结束这个闭包。外层还能取回 pending，把已经装好的页一起归还。
    let result = (|| {
        pending.prepare_segments(file, &image)?;
        // 只映射可读写的栈区，栈下保护页保持无映射。
        pending
            .space
            .map_user_range_atomic(STACK_LOW, STACK_PAGES, Permissions::READ_WRITE)
            .map_err(Error::Memory)?;
        user_copy::copy_out(&pending.space, stack.sp, &stack.bytes).map_err(Error::Copy)
    })();
    if let Err(error) = result {
        // 若回收本身失败，问号优先返回 Rollback。成功时才返回最初的装载错误。
        pending.release()?;
        return Err(error);
    }
    Ok(pending)
}
