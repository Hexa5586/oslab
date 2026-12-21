#![no_std]
#![deny(unsafe_op_in_unsafe_fn)]

//! 从 S 态通过 `ecall` 调用 OpenSBI。
//!
//! 先读 [`SbiRet::error`]。固件错误和用户系统调用错误各有一套编号。
//! 例如，查询 TIME 扩展时，先确认 `error == SBI_SUCCESS`，再看 `value`
//! 是否非零。设置时钟时只检查 `error` 即可。

mod arch;

/// 查询版本和可用扩展。
pub const SBI_EID_BASE: usize = 0x10;
/// 设置时钟中断。
pub const SBI_EID_TIME: usize = 0x5449_4d45;
/// 关机或重启。
pub const SBI_EID_SRST: usize = 0x5352_5354;

/// 调用成功。
pub const SBI_SUCCESS: isize = 0;
/// 其他失败。
pub const SBI_ERR_FAILED: isize = -1;
/// 不支持此操作。
pub const SBI_ERR_NOT_SUPPORTED: isize = -2;
/// 参数无效。
pub const SBI_ERR_INVALID_PARAM: isize = -3;
/// 操作被拒绝。
pub const SBI_ERR_DENIED: isize = -4;
/// 地址无效。
pub const SBI_ERR_INVALID_ADDRESS: isize = -5;
/// 已经可用。
pub const SBI_ERR_ALREADY_AVAILABLE: isize = -6;
/// 已经启动。
pub const SBI_ERR_ALREADY_STARTED: isize = -7;
/// 已经停止。
pub const SBI_ERR_ALREADY_STOPPED: isize = -8;
/// 没有可用的共享内存。
pub const SBI_ERR_NO_SHMEM: isize = -9;
/// 当前状态不允许此操作。
pub const SBI_ERR_INVALID_STATE: isize = -10;
/// 范围无效。
pub const SBI_ERR_BAD_RANGE: isize = -11;
/// 等待超时。
pub const SBI_ERR_TIMEOUT: isize = -12;
/// 输入输出失败。
pub const SBI_ERR_IO: isize = -13;
/// 目标已锁定，操作被拒绝。
pub const SBI_ERR_DENIED_LOCKED: isize = -14;

// a6 选择扩展内部的功能。TIME 和 SRST 的功能号都是 0，靠 a7 区分。
const BASE_GET_SPEC_VERSION: usize = 0;
const BASE_GET_IMPL_ID: usize = 1;
const BASE_GET_IMPL_VERSION: usize = 2;
const BASE_PROBE_EXTENSION: usize = 3;
const BASE_GET_MVENDORID: usize = 4;
const BASE_GET_MARCHID: usize = 5;
const BASE_GET_MIMPID: usize = 6;
const TIME_SET_TIMER: usize = 0;
const SRST_SYSTEM_RESET: usize = 0;

/// 和 C 布局相同的两个返回值。调用失败或没有定义结果时，本库将 `value` 置零。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(C)]
pub struct SbiRet {
    /// a0 返回的有符号状态值。
    pub error: isize,
    /// 仅在调用成功且该功能定义结果时有意义。
    pub value: usize,
}

/// `ecall` 刚返回时 a0 和 a1 里的值。
#[derive(Clone, Copy)]
pub(crate) struct RawResult {
    pub(crate) error: isize,
    pub(crate) value: usize,
}

fn word_result(raw: RawResult) -> SbiRet {
    SbiRet {
        error: raw.error,
        value: if raw.error == SBI_SUCCESS {
            raw.value
        } else {
            0
        },
    }
}

fn base_call(fid: usize, arg0: usize) -> SbiRet {
    // BASE 只查编号，不传指针。探测扩展时 a0 放待查的扩展号，a7 仍选 BASE。
    word_result(unsafe { arch::call(arg0, 0, 0, 0, 0, 0, fid, SBI_EID_BASE) })
}

/// 查询固件支持的 SBI 规范版本。
///
/// 先查 `error`。为 0 时，`value` 的第 30 至 24 位是主版本，低 24 位是次版本。出错时忽略 `value`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_spec_version() -> SbiRet {
    base_call(BASE_GET_SPEC_VERSION, 0)
}

/// 固件实现编号。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_impl_id() -> SbiRet {
    base_call(BASE_GET_IMPL_ID, 0)
}

/// 固件自己的版本号，编码方式由实现决定。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_impl_version() -> SbiRet {
    base_call(BASE_GET_IMPL_VERSION, 0)
}

/// 向 BASE 查询一项扩展，区分“查询出错”和“查询成功但没有这项扩展”。
///
/// - `eid`  待查询的扩展号，按有符号 32 位整数扩展到机器字。例如 TIME 用 `0x54494d45`，SRST 用 `0x53525354`。
///
/// `error` 为 0 时，`value` 非零表示支持，零表示不支持。`error` 非零时忽略 `value`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_probe_extension(eid: usize) -> SbiRet {
    base_call(BASE_PROBE_EXTENSION, eid)
}

/// 处理器厂商编号。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_mvendorid() -> SbiRet {
    base_call(BASE_GET_MVENDORID, 0)
}

/// 处理器架构编号。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_marchid() -> SbiRet {
    base_call(BASE_GET_MARCHID, 0)
}

/// 处理器实现编号。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_mimpid() -> SbiRet {
    base_call(BASE_GET_MIMPID, 0)
}

/// 设置下一次时钟中断的绝对期限。
///
/// - `absolute_ticks`  到期时 `time` 的读数，单位与 `rdtime` 相同，范围是整个 64 位无符号区间。
///   希望再等 n 个计数单位时，先检查加法不溢出，再传当前读数加 n。全 1 用于将期限推至最远。
///
/// `error` 为 0 表示成功，否则给出固件错误码。忽略 `value`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_time_set_timer(absolute_ticks: u64) -> SbiRet {
    // RV64 的 a0 能完整装下 64 位截止时刻。
    let raw = unsafe {
        arch::call(
            absolute_ticks as usize,
            0,
            0,
            0,
            0,
            0,
            TIME_SET_TIMER,
            SBI_EID_TIME,
        )
    };
    SbiRet {
        error: raw.error,
        value: 0,
    }
}

/// 请固件关机或重启。关机前要另行排空串口。
///
/// - `reset_type`  标准类型为 0（关机）、1（冷重启）和 2（热重启）。可用类型取决于固件。
/// - `reason`  标准原因为 0（不指定原因）和 1（系统故障）。实验中正常关机时两个参数都传 0。
///
/// 成功时不返回。若收到返回值，读取 `error` 中的固件错误码，忽略 `value`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_system_reset(reset_type: u32, reason: u32) -> SbiRet {
    arch::fence_iorw();
    // 两个参数都是固件规定的 32 位字段，扩展到机器字时高位补零。
    let raw = unsafe {
        arch::call(
            reset_type as usize,
            reason as usize,
            0,
            0,
            0,
            0,
            SRST_SYSTEM_RESET,
            SBI_EID_SRST,
        )
    };
    // 固件若意外返回成功，不能让内核从关机处继续执行。
    if raw.error == SBI_SUCCESS {
        loop {
            core::hint::spin_loop();
        }
    }
    SbiRet {
        error: raw.error,
        value: 0,
    }
}
