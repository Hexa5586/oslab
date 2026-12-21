// 基础系统调用号，执行 ecall 前放入 a7。
pub(crate) const SYS_READ: u64 = 63;
pub(crate) const SYS_WRITE: u64 = 64;
pub(crate) const SYS_EXIT: u64 = 93;
pub(crate) const SYS_SLEEP: u64 = 101;
pub(crate) const SYS_YIELD: u64 = 124;
