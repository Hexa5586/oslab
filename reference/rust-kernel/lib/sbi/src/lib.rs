#![no_std]
#![deny(unsafe_op_in_unsafe_fn)]

//! 从 S 态通过 `ecall` 调用 OpenSBI。
//!
//! 先读 [`SbiRet::error`]。固件错误和用户系统调用错误各有一套编号。
//! 例如，查询 TIME 扩展时，先确认 `error == SBI_SUCCESS`，再看 `value`
//! 是否非零。设置时钟时只检查 `error` 即可。

mod arch;

/// a7 中的 BASE 扩展号。可查询固件、处理器信息以及其他扩展是否可用。
pub const SBI_EID_BASE: usize = 0x10;
/// a7 中的 TIME 扩展号。功能 0 接收下一次时钟中断的绝对拍数。
pub const SBI_EID_TIME: usize = 0x5449_4d45;
/// a7 中的 SRST 扩展号。功能 0 用于关机、冷重启或热重启。
pub const SBI_EID_SRST: usize = 0x5352_5354;

/// a0 为零表示调用成功。若功能还定义了结果，再从 a1 读取。
pub const SBI_SUCCESS: isize = 0;
/// 固件报告一般性失败，没有给出更具体的错误类别。
pub const SBI_ERR_FAILED: isize = -1;
/// 固件不支持所请求的扩展、功能或操作。
pub const SBI_ERR_NOT_SUPPORTED: isize = -2;
/// 传给该功能的参数不符合要求，例如取值超出规定范围。
pub const SBI_ERR_INVALID_PARAM: isize = -3;
/// 固件拒绝执行请求。应核对调用方是否有权进行这项操作。
pub const SBI_ERR_DENIED: isize = -4;
/// 传入的地址无效，固件无法按请求访问相应内存。
pub const SBI_ERR_INVALID_ADDRESS: isize = -5;
/// 请求提供的资源或服务已经可用，无须再次启用。
pub const SBI_ERR_ALREADY_AVAILABLE: isize = -6;
/// 请求启动的目标已经启动，不能重复启动。
pub const SBI_ERR_ALREADY_STARTED: isize = -7;
/// 请求停止的目标已经停止，不能重复停止。
pub const SBI_ERR_ALREADY_STOPPED: isize = -8;
/// 该操作需要共享内存，但当前没有可用的共享区域。
pub const SBI_ERR_NO_SHMEM: isize = -9;
/// 当前状态不满足请求的前提，需要先检查操作顺序。
pub const SBI_ERR_INVALID_STATE: isize = -10;
/// 请求给出的范围无效，应一并核对起点和长度。
pub const SBI_ERR_BAD_RANGE: isize = -11;
/// 操作未在允许的等待时间内完成，固件报告超时。
pub const SBI_ERR_TIMEOUT: isize = -12;
/// 处理请求时发生输入输出错误，调用者不能把结果视为成功。
pub const SBI_ERR_IO: isize = -13;
/// 目标已锁定，固件拒绝修改。
pub const SBI_ERR_DENIED_LOCKED: isize = -14;

// a6 选择扩展内部的功能。TIME 和 SRST 的功能号都是 0，靠 a7 区分。

/// BASE 的规范版本查询。结果编码主、次版本，和固件自身的版本分开。
const BASE_GET_SPEC_VERSION: usize = 0;
/// BASE 的固件实现编号查询，用来识别提供服务的 SBI 实现。
const BASE_GET_IMPL_ID: usize = 1;
/// BASE 的实现版本查询，编码方式由该固件决定。
const BASE_GET_IMPL_VERSION: usize = 2;
/// BASE 的扩展探测功能。在 a0 中指定待查扩展，a7 仍选择 BASE。
const BASE_PROBE_EXTENSION: usize = 3;
/// 通过 BASE 读处理器厂商编号，对应机器态寄存器 mvendorid。
const BASE_GET_MVENDORID: usize = 4;
/// 通过 BASE 读处理器架构编号，对应机器态寄存器 marchid。
const BASE_GET_MARCHID: usize = 5;
/// 通过 BASE 读处理器实现编号，对应机器态寄存器 mimpid。
const BASE_GET_MIMPID: usize = 6;
/// TIME 扩展的功能 0。把下一次时钟中断的绝对拍数传给固件。
const TIME_SET_TIMER: usize = 0;
/// SRST 扩展的功能 0。与 TIME 用相同功能号，通过 a7 区分关机或复位请求。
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
    /// 刚从 a0 读出的有符号机器字。0 为成功，负值表示 SBI 错误。
    pub(crate) error: isize,
    /// a1 的原始位值。调用失败或功能未定义结果时不能解释它。
    pub(crate) value: usize,
}

/// 把提供一个结果字的 BASE 查询 `raw` 转换为公开的 `SbiRet`。保留错误码，只在成功时采用结果字。
fn word_result(raw: RawResult) -> SbiRet {
    SbiRet {
        error: raw.error,
        // 失败时将未定义的 a1 清零，调用者仍须先读 error 来区分合法的零值。
        value: if raw.error == SBI_SUCCESS {
            raw.value
        } else {
            0
        },
    }
}

/// 调用 BASE 内部的功能 `fid`。`arg0` 是要探测的扩展号，其他查询传 0。
/// 返回状态和查询结果，失败时保留固件错误码并把结果置零。
fn base_call(fid: usize, arg0: usize) -> SbiRet {
    // BASE 只查编号，不传指针。探测扩展时 a0 放待查的扩展号，a7 仍选 BASE。
    word_result(unsafe { arch::call(arg0, 0, 0, 0, 0, 0, fid, SBI_EID_BASE) })
}

/// 查询固件支持的 SBI 规范版本。
///
/// 先查 `error`。为 0 时，`value` 的第 30 至 24 位是主版本，低 24 位是次版本。出错时忽略 `value`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_spec_version() -> SbiRet {
    // BASE 的功能 0 不带参数。第二个实参给 a0 补零，版本字段留给调用者拆分。
    base_call(BASE_GET_SPEC_VERSION, 0)
}

/// 向 BASE 查询当前固件是哪一种 SBI 实现。
/// `error` 为 0 时，`value` 是固件实现编号。失败时只看 `error`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_impl_id() -> SbiRet {
    // 功能 1 返回固件实现编号。要解释下一项实现版本，先确定是哪一种固件。
    base_call(BASE_GET_IMPL_ID, 0)
}

/// 查询固件自身的版本，具体编码由实现决定。
/// `error` 为 0 时，`value` 是实现定义的版本值。失败时只看 `error`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_impl_version() -> SbiRet {
    // 这里选择功能 2，不能套用功能 0 的主、次版本掩码。
    base_call(BASE_GET_IMPL_VERSION, 0)
}

/// 向 BASE 查询一项扩展，区分“查询出错”和“查询成功但没有这项扩展”。
///
/// - `eid`  待查询的扩展号，按有符号 32 位整数扩展到机器字。例如 TIME 用 `0x54494d45`，SRST 用 `0x53525354`。
///
/// `error` 为 0 时，`value` 非零表示支持，零表示不支持。`error` 非零时忽略 `value`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_probe_extension(eid: usize) -> SbiRet {
    // 待查的 eid 放入 a0。实际执行的仍是 BASE 的功能 3，因此 a7 保持为 BASE。
    base_call(BASE_PROBE_EXTENSION, eid)
}

/// 请固件代读机器态的 mvendorid，识别当前处理器厂商。
/// `error` 为 0 时，`value` 是处理器厂商编号。失败时只看 `error`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_mvendorid() -> SbiRet {
    // S 态通过功能 4 取厂商信息，无需直接访问机器态寄存器。
    base_call(BASE_GET_MVENDORID, 0)
}

/// 请固件代读机器态的 marchid，识别当前处理器架构。
/// `error` 为 0 时，`value` 是处理器架构编号。失败时只看 `error`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_marchid() -> SbiRet {
    // 在 a6 选择功能 5，查询的是当前处理器，a0 不需要再给出 hart 编号。
    base_call(BASE_GET_MARCHID, 0)
}

/// 请固件代读机器态的 mimpid，区分同一架构的不同处理器实现。
/// `error` 为 0 时，`value` 是处理器实现编号。失败时只看 `error`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_sbi_base_get_mimpid() -> SbiRet {
    // 功能 6 返回处理器实现编号，固件自身的实现编号要用功能 1 查询。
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
    // 这个功能没有另外的结果字，只把 a0 的状态交给调用者。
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
    // 先让此前的内存和设备访问有序。串口是否发完仍须由调用者在进入这里前检查。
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
    // 这个功能没有另外的结果字，只把 a0 的状态交给调用者。
    SbiRet {
        error: raw.error,
        value: 0,
    }
}
