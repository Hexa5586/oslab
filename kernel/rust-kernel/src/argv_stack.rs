//! 在内核中先排好用户启动参数，再整体复制到用户栈。
//!
//! 以 `cat notes` 为例，设栈顶为 T。两个字符串连同结尾的零字节共占 10 字节。
//! 从 sp 起的五个 8 字节字依次是 2、T-10、T-6、0、0。总计 50 字节，
//! 按 16 字节向下对齐后 sp 为 T-64，参数表和字符串之间留出 14 字节空隙。

use crate::abi;
use alloc::{vec, vec::Vec};

/// 用户栈的虚拟地址上界。栈向低地址生长，所以栈顶本身不占一个可写字节。
pub const STACK_TOP: usize = abi::USER_STACK_TOP as usize;

/// 用户程序入口所需的栈帧副本。复制到用户栈后即可释放内核中的副本。
pub struct Frame {
    /// 入口栈指针，按 16 字节对齐，指向存放 argc 的第一个 8 字节字。
    pub sp: usize,
    /// 对应用户区间 `sp..STACK_TOP` 的字节。
    pub(crate) bytes: Vec<u8>,
}

/// 判断一段字节是否是不含零字节的 UTF-8 文本。空串也是合法的。
pub fn valid_argument(bytes: &[u8]) -> bool {
    !bytes.contains(&0) && core::str::from_utf8(bytes).is_ok()
}

impl Frame {
    /// 按 argv 顺序接收参数原文，不带结尾零字节。
    /// 成功时返回拥有全部内容的 `Frame`，不再借用调用者传入的数据。
    pub fn prepare(args: &[&[u8]]) -> Result<Self, ()> {
        if args.len() > abi::USER_ARGC_MAX as usize {
            return Err(());
        }

        // 每个字符串都要在用户栈上另占一个零字节结尾，空串也要占一个。
        let mut total = 0;
        for arg in args {
            if arg.len() > abi::USER_ARG_BYTES_MAX as usize
                || !valid_argument(arg)
            {
                return Err(());
            }
            total += arg.len() + 1;
        }
        if total > abi::USER_ARG_TOTAL_BYTES_MAX as usize {
            return Err(());
        }

        // 三个额外的 8 字节字分别放 argc、argv 的结束空指针和 envp 的结束空指针。
        let sp = (STACK_TOP - total - (args.len() + 3) * 8) & !15;

        // 向下对齐最多增加 15 个字节，要用对齐后的实际大小检查上限。
        if STACK_TOP - sp > abi::SPAWN_MAXIMUM_INITIAL_FRAME_BYTES as usize {
            return Err(());
        }

        // 先全部清零，两个结束空指针、对齐空隙和字符串结尾零字节无需再填。
        let mut bytes = vec![0; STACK_TOP - sp];
        bytes[..8].copy_from_slice(&(args.len() as u64).to_le_bytes());

        // 字符串从高地址向下放，但参数表中的指针仍按参数顺序填写。
        let mut cursor = STACK_TOP;
        for (i, arg) in args.iter().enumerate().rev() {
            cursor -= arg.len() + 1;
            let start = cursor - sp;
            bytes[start..start + arg.len()].copy_from_slice(arg);

            // 第 i 个参数对应的指针放在第 i+1 个字。
            let pointer = (i + 1) * 8;
            bytes[pointer..pointer + 8]
                .copy_from_slice(&(cursor as u64).to_le_bytes());
        }

        Ok(Self { sp, bytes })
    }
}