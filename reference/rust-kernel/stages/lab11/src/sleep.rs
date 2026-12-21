//! 一个时钟要管三件事。有人跑完一片，有人睡够了，还有人在等串口。
//! 回到调度器时，只有刚交出处理器的那一片可以撤掉。

use crate::{
    task, time,
    trap::TrapFrame,
    user_copy::{self, Direction},
};
use core::{
    arch::asm,
    sync::atomic::{AtomicBool, AtomicU64, Ordering},
};

/// 每轮时间片的长度。本机 10000 拍为 1 毫秒，调入任务时从当前时刻重新计算。
const QUANTUM_TICKS: u64 = 10_000;
/// 输入有等待者时每 10 毫秒检查一次串口。慢速模拟器上也应给用户任务留出运行时间。
const INPUT_PERIOD: u64 = 100_000;
/// 没有相应事件时使用的标记。传给固件时将中断推迟到计数器的最大值。
const INFINITE: u64 = u64::MAX;

/// 本轮时间片结束的绝对拍数。交出处理器或到期时清为 `INFINITE`。
static QUANTUM: AtomicU64 = AtomicU64::new(INFINITE);
/// 下一次串口轮询的绝对拍数。只要还有等待者，其他任务让出时不会推迟它。
static NEXT_INPUT: AtomicU64 = AtomicU64::new(INFINITE);
/// 时钟中断留下的抢占请求。在返回 U 态前取走，或由主动切走的任务一并清除。
static EXPIRED: AtomicBool = AtomicBool::new(false);

/// 在时间片、睡眠和输入中挑出下一次时钟中断的绝对时刻，更新固件预约。
/// 没有事件就撤去旧期限，计算溢出或设置失败时停止。
fn arm_event() {
    let now = time::now();
    let quantum = QUANTUM.load(Ordering::Relaxed);
    let mut input = NEXT_INPUT.load(Ordering::Relaxed);
    // 只在还没有约定时间时安排下一次检查。否则另一个任务不停 yield，输入就可能一直被推迟。
    if !task::has_input_waiters() {
        input = INFINITE;
    } else if input == INFINITE {
        input = now.checked_add(INPUT_PERIOD).expect("串口检查时刻溢出");
    }
    NEXT_INPUT.store(input, Ordering::Relaxed);
    // 将尚未安排的项转成 None，让三个候选统一以刚才采样的 now 为基准比较。
    let next = time::next_deadline(
        now,
        [
            (quantum != INFINITE).then_some(quantum),
            task::next_sleep_deadline(now),
            (input != INFINITE).then_some(input),
        ],
    );
    time::set_absolute(next).expect("无法设置下一次时钟中断");
}

/// 任务交还处理器时撤销本轮时间片和抢占请求。仍需安排睡眠或串口事件，避免空闲时无人唤醒。
pub fn end_user_quantum() {
    // 若仍沿用刚过期的时刻，固件会立即再次触发中断。
    QUANTUM.store(INFINITE, Ordering::Relaxed);
    EXPIRED.store(false, Ordering::Relaxed);
    arm_event();
}

/// 刚选中一个任务，给它完整的一片。别人在这期间醒来，不能给它续期。
fn arm_new_quantum() {
    // 把时长换成绝对拍数。加法若回绕会被固件当作已经到期。
    let next = time::now()
        .checked_add(QUANTUM_TICKS)
        .expect("时间片截止时刻溢出");
    QUANTUM.store(next, Ordering::Relaxed);
    arm_event();
}

/// 看 sie.STIE 是否已经打开。这样同一套切换代码也能用来先试主动让出。
pub fn begin_user_quantum() {
    let enabled: usize;
    unsafe { asm!("csrr {}, sie", out(reg) enabled, options(nostack)) };
    // 第 5 位是 STIE。只练习主动让出时不设置抢占期限。
    if enabled & 32 != 0 {
        arm_new_quantum();
    }
}

/// 先关 S 态全局中断，设好期限，再允许 S 态时钟中断。进入 U 态以后就可以抢占。
pub fn start_production_preemption() {
    unsafe { asm!("csrci sstatus, 2", options(nostack)) };
    // 在打开单独的时钟中断使能之前，先让固件有一个有效的目标时刻。
    arm_new_quantum();
    unsafe { asm!("csrs sie, {mask}", mask = in(reg) 1usize << 5, options(nostack)) };
}

/// 按 `frame` 中 a0 指向的请求睡眠，a1 指向可选的剩余时间输出，0 表示省略。
/// 两个用户缓冲区各 16 字节。成功返回 `Ok(())`，参数、地址或换算有误返回正错误号。
/// 只有实际睡眠并被唤醒后才把剩余时间写成零。
pub(crate) fn sleep(frame: &TrapFrame) -> Result<(), i64> {
    let remainder = frame.x[11];
    let mut bytes = [0; 16];
    // 先查完整请求和可选输出的读写权限。返回闭包后再换栈，避免跨越等待持有任务表。
    task::with_current_space(|space| {
        user_copy::validate(space, frame.x[10], 16, Direction::ReadFromUser)?;
        if remainder != 0 {
            user_copy::validate(space, remainder, 16, Direction::WriteToUser)?;
        }
        user_copy::copy_in(space, frame.x[10], &mut bytes)
    })
    .map_err(user_copy::Error::errno)?;
    // 两个有符号 64 位数，按小端序存放。用户不一定把它们放在同一页里。
    let seconds = i64::from_le_bytes(bytes[..8].try_into().unwrap());
    let nanos = i64::from_le_bytes(bytes[8..].try_into().unwrap());
    if seconds < 0 || !(0..1_000_000_000).contains(&nanos) {
        return Err(crate::abi::EINVAL);
    }
    // 时长为零仍须通过上述地址检查，但不用调度，也不写剩余时间。
    if seconds == 0 && nanos == 0 {
        return Ok(());
    }
    let deadline = time::absolute_deadline(time::now(), seconds as u64, nanos as u32)
        .ok_or(crate::abi::EOVERFLOW)?;

    // 在这行让出处理器。等我们再运行时，才能把剩余时间写回去。
    task::sleep_current(deadline);
    // 此时重新借用同一任务的空间。若已验证的输出突然不可写，说明映射意外发生了变化。
    if remainder != 0 {
        task::with_current_space(|space| user_copy::copy_out(space, remainder, &[0; 16]))
            .expect("唤醒后应能写回剩余时间");
    }
    Ok(())
}

/// 处理已到期的睡眠和输入。时间片也到期时，先记下轮换请求。
pub fn timer() {
    let now = time::now();
    // 同一拍到期的睡眠先入队，然后才轮到等输入的任务。
    let mut woke = task::wake_due(now);
    let input = NEXT_INPUT.load(Ordering::Relaxed);
    if input != INFINITE && time::reached(now, input) {
        // 本次预约已经用掉。仍有读者时由 arm_event 安排下一次检查。
        NEXT_INPUT.store(INFINITE, Ordering::Relaxed);
        woke += usize::from(crate::stdio::poll_stdin());
    }
    let quantum = QUANTUM.load(Ordering::Relaxed);
    if task::current_id().is_some() && quantum != INFINITE && time::reached(now, quantum) {
        // 清除已过期的期限，防止在返回用户态之前被同一次时钟反复打断。
        EXPIRED.store(true, Ordering::Relaxed);
        QUANTUM.store(INFINITE, Ordering::Relaxed);
    }

    // 刚刚叫醒了一个任务，调度器会替它设下一次时钟。先撤下已经到期的那一次。
    if task::current_id().is_none() && woke > 0 {
        time::set_absolute(INFINITE).expect("无法取消空闲时钟");
    } else {
        arm_event();
    }
}

/// 检查 `frame` 中的 SPP。只有确定下一步要回到 U 态时，才兑现时钟留下的抢占请求。
pub fn before_user_return(frame: &mut TrapFrame) {
    // 利用短路求值，返回 S 态时不会执行 swap，请求会留到下一次返回用户态。
    if frame.sstatus & 0x100 == 0 && EXPIRED.swap(false, Ordering::Relaxed) {
        task::yield_current();
    }
}
