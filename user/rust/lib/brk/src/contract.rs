// 用户库用同一个 brk 调用来查询和调整堆尾。
pub(crate) const SYS_BRK: u64 = 214;
pub(crate) const ENOMEM: i32 = 12;
