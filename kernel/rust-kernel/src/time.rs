//! 读取硬件计数器、比较绝对期限，并向固件预约下一次时钟中断。

use core::arch::asm;

/// 64 位计数器半圈的大小。两个时刻相差不到半圈时，
/// 可以用无符号差值判断谁在前、谁已经到期。
const HALF_RANGE: u64 = 1u64 << 63;

/// 读取当前时间计数器的绝对拍数。
pub fn now() -> u64 {
    let ticks: u64;
    unsafe {
        asm!("csrr {out}, time", out = out(reg) ticks, options(nomem, nostack));
    }
    ticks
}

/// 判断 `current` 是否已经到达或超过 `deadline`。
pub fn reached(current: u64, deadline: u64) -> bool {
    current.wrapping_sub(deadline) < HALF_RANGE
}

/// 请固件在 `absolute_ticks` 这一拍触发时钟中断。
/// 传 `u64::MAX` 表示取消当前预约。
pub fn set_absolute(absolute_ticks: u64) -> Result<(), isize> {
    let result = crate::sbi::oslab_sbi_time_set_timer(absolute_ticks);
    if result.error == crate::sbi::SBI_SUCCESS {
        Ok(())
    } else {
        Err(result.error)
    }
}

/// 每秒的纳秒数。
const NANOS_PER_SECOND: u64 = 1_000_000_000;

/// 本机每秒的时钟拍数。
const TICKS_PER_SECOND: u64 = crate::platform::TIMEBASE_FREQUENCY_HZ;

/// 从 current 起再等 seconds 秒加 nanoseconds 纳秒，返回绝对截止拍数。
/// 纳秒分量越界、计算溢出或时长达到半个计数周期时返回 `None`。
pub fn absolute_deadline(
    current: u64,
    seconds: u64,
    nanoseconds: u32,
) -> Option<u64> {
    if u64::from(nanoseconds) >= NANOS_PER_SECOND {
        return None;
    }

    // 纳秒换算成拍数要向上取整，保证不会比用户要求的时间早醒。
    let fraction = u64::from(nanoseconds)
        .checked_mul(TICKS_PER_SECOND)?
        .div_ceil(NANOS_PER_SECOND);
    let duration = seconds
        .checked_mul(TICKS_PER_SECOND)?
        .checked_add(fraction)?;

    // 超过半圈后无法用无符号差值判断先后。
    if duration >= HALF_RANGE {
        return None;
    }

    current.checked_add(duration)
}

/// 从若干候选绝对期限中选出最早的一个。
/// 已经到期的项按“现在”处理；没有任何事件时返回 u64::MAX。
pub fn next_deadline(current: u64, events: [Option<u64>; 3]) -> u64 {
    events
        .into_iter()
        .flatten()
        .map(|deadline| {
            if reached(current, deadline) {
                current
            } else {
                deadline
            }
        })
        .min_by_key(|deadline| deadline.wrapping_sub(current))
        .unwrap_or(u64::MAX)
}