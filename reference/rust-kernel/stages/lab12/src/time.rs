//! 把用户说的“还要睡多久”换成固件能用的“到哪一拍叫醒我”。

use core::arch::asm;

/// 每秒纳秒数。用户请求里的纳秒分量必须小于这个值。
const NANOS_PER_SECOND: u64 = 1_000_000_000;
/// 64 位计数器一整圈的一半，单位为拍。两个时刻至少相差这么多时，不能仅靠无符号差判断先后。
const HALF_RANGE: u64 = 1u64 << 63;
/// 平台给出的 `time` 计数器频率。本机每秒一千万拍，每拍 100 纳秒。
const TICKS_PER_SECOND: u64 = crate::platform::TIMEBASE_FREQUENCY_HZ;

/// 返回当前 `time` 硬件计数器的 64 位绝对拍数，用作计算期限的起点。
pub fn now() -> u64 {
    let ticks: u64;
    // 直接读取计数寄存器。关闭中断时它也会继续计时。
    unsafe { asm!("csrr {out}, time", out = out(reg) ticks, options(nomem, nostack)) };
    ticks
}

/// 从绝对拍数 `current` 起再等待 `seconds` 秒加 `nanoseconds` 纳秒，返回绝对截止拍数。
/// 纳秒分量达到一秒、运算溢出或时长达到半个计数周期时返回 `None`。
pub fn absolute_deadline(current: u64, seconds: u64, nanoseconds: u32) -> Option<u64> {
    if u64::from(nanoseconds) >= NANOS_PER_SECOND {
        return None;
    }
    // 整秒和纳秒分开换算。小数拍向上取整，哪怕只多一纳秒也要多等一拍。
    let fraction = u64::from(nanoseconds)
        .checked_mul(TICKS_PER_SECOND)?
        .div_ceil(NANOS_PER_SECOND);
    let duration = seconds
        .checked_mul(TICKS_PER_SECOND)?
        .checked_add(fraction)?;
    // 只有时长小于半圈，reached 才能通过差值判断先后。最后一步也拒绝绝对值回绕。
    if duration >= HALF_RANGE {
        return None;
    }
    current.checked_add(duration)
}

/// 比较相差不到半个计数周期的绝对拍数。`current` 已到或超过 `deadline` 时为真。
/// 若还差一拍，无符号差回绕为 `u64::MAX`，落在半圈外。
pub fn reached(current: u64, deadline: u64) -> bool {
    // wrapping_sub 明确使用模 2 的 64 次方的差，比较未来时刻也不会因下溢而中止。
    current.wrapping_sub(deadline) < HALF_RANGE
}

/// 从 `events` 给出的时间片、睡眠和串口期限中选出最近的绝对拍数。
/// 以 `current` 为准，到期项返回当前拍数，三者都缺席返回 `u64::MAX`。
pub fn next_deadline(current: u64, events: [Option<u64>; 3]) -> u64 {
    events
        .into_iter()
        // 跳过 None，先把已到期的候选统一折算为现在，确保它们都排在未来事件前面。
        .flatten()
        .map(|deadline| {
            if reached(current, deadline) {
                current
            } else {
                deadline
            }
        })
        // 以距离当前还差的拍数为键，保留对应的绝对时刻。
        .min_by_key(|deadline| deadline.wrapping_sub(current))
        .unwrap_or(u64::MAX)
}

/// 请求固件在计数器到达 `absolute_ticks` 时触发中断，传最大值可撤销当前预约。
/// 成功返回 `Ok(())`，失败返回固件的原始错误值。
pub fn set_absolute(absolute_ticks: u64) -> Result<(), isize> {
    // 固件接收绝对值。若直接传入相对时长，目标很可能早已过去。
    let result = oslab_sbi::oslab_sbi_time_set_timer(absolute_ticks);
    if result.error == oslab_sbi::SBI_SUCCESS {
        Ok(())
    } else {
        Err(result.error)
    }
}

/// 退出调度循环时，关闭 SIE，再清掉时钟使能位 STIE。
pub fn disable_interrupts() {
    unsafe {
        // 先清 SIE，避免在修改 STIE 的过程中又进入一次中断处理。
        asm!("csrci sstatus, 2", options(nostack));
        asm!("csrc sie, {mask}", mask = in(reg) 1usize << 5, options(nostack));
    }
}
