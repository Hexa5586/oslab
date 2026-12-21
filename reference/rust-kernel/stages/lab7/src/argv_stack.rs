//! 先在内核堆里拼好参数帧。写入指针表的地址都属于用户，不能指向这个 Vec。
//!
//! 以 `cat notes` 为例，设 T 是栈顶。两个字符串加上结尾的 NUL 共占十个字节。
//! 从 sp 起的五个八字节字依次是 2、T-10、T-6、0、0。总计 50 字节，按 16 字节
//! 向下对齐后 sp 为 T-64，表与字符串之间留出 14 个字节的填充。

use crate::abi;
use alloc::{vec, vec::Vec};

/// 用户栈的虚拟地址上界。栈向低地址生长，所以栈顶本身不占一个可写字节。
pub const STACK_TOP: usize = abi::USER_STACK_TOP as usize;
/// 最低可写的用户栈页起点，它的下一张低地址页保留作保护页。
pub const STACK_LOW: usize = STACK_TOP - abi::USER_STACK_SIZE as usize;

/// 用户程序入口所需的栈帧副本。把它复制到目标栈后即可释放内核中的副本。
pub struct Frame {
    /// 入口栈指针，按 16 字节对齐，指向存有 argc 的第一个八字节字。
    pub sp: usize,
    /// 对应用户区间 `sp..STACK_TOP` 的字节，依次含参数个数、指针、两个空指针、填充和字符串。
    pub(crate) bytes: Vec<u8>,
}

/// 判断 `bytes` 是否是不含 NUL 的 UTF-8。空切片是合法空串，返回 true。
/// 这里不检查长度，长度和字符串末尾另加的 NUL 由组装参数帧的一方处理。
pub fn valid_argument(bytes: &[u8]) -> bool {
    // 参数以零结尾，内容中的零会让用户程序提前停止。随后才检查整个字符串的编码。
    !bytes.contains(&0) && core::str::from_utf8(bytes).is_ok()
}

impl Frame {
    /// 计算用户地址时从栈顶往下走，访问临时副本时要减去 sp。
    /// `args` 按 argv 顺序提供参数原文，不带结尾 NUL。成功返回拥有全部内容的 `Frame`，
    /// 不再借用参数。个数、单项长度、编码、总长度或对齐后的帧大小不合要求时返回 `Err(())`。
    pub fn prepare(args: &[&[u8]]) -> Result<Self, ()> {
        if args.len() > abi::USER_ARGC_MAX as usize {
            return Err(());
        }
        // 每个字符串都要在栈上另占一个 NUL。即使参数是空串，也要计一个字节。
        let mut total = 0;
        for arg in args {
            if arg.len() > abi::USER_ARG_BYTES_MAX as usize || !valid_argument(arg) {
                return Err(());
            }
            total += arg.len() + 1;
        }
        if total > abi::USER_ARG_TOTAL_BYTES_MAX as usize {
            return Err(());
        }

        // 三个额外的字分别放 argc、argv 的结束指针和空 envp 的结束指针。
        let sp = (STACK_TOP - total - (args.len() + 3) * 8) & !15;
        // 向下对齐最多增加 15 个字节，所以要用对齐后的实际大小检查栈帧限制。
        if STACK_TOP - sp > abi::SPAWN_MAXIMUM_INITIAL_FRAME_BYTES as usize {
            return Err(());
        }
        // 先清零，两个结束指针、对齐空隙和各个 NUL 无需再逐个填入。
        let mut bytes = vec![0; STACK_TOP - sp];
        bytes[..8].copy_from_slice(&(args.len() as u64).to_le_bytes());

        // 第 i 个字符串从高地址向下放。对应的指针始终写在第 i+1 个字。
        let mut cursor = STACK_TOP;
        for (i, arg) in args.iter().enumerate().rev() {
            cursor -= arg.len() + 1;
            // start 是临时数组的下标，写给用户的指针必须是完整的用户虚拟地址 cursor。
            let start = cursor - sp;
            bytes[start..start + arg.len()].copy_from_slice(arg);
            let pointer = (i + 1) * 8;
            bytes[pointer..pointer + 8].copy_from_slice(&(cursor as u64).to_le_bytes());
        }
        Ok(Self { sp, bytes })
    }
}
