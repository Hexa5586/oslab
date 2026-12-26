//! 时间片、时钟抢占和 sleep 等待。时钟每次只预约一个期限，
//! 因此需要从当前时间片和所有睡眠期限中挑最近的一个。

use crate::abi;
use crate::platform;
use crate::task;
use crate::time;
use core::sync::atomic::{AtomicBool, AtomicU64, Ordering};

/// 每轮时间片长度。本机每秒 1000 万拍，10000 拍是 1 毫秒。
const QUANTUM_TICKS: u64 = 10_000;

/// 没有时间片或已经取消时使用的标记。
const INFINITE: u64 = u64::MAX;

/// 每秒的纳秒数。
const NANOS_PER_SECOND: u64 = 1_000_000_000;

/// 本机每秒的时钟拍数。
const TICKS_PER_SECOND: u64 = platform::TIMEBASE_FREQUENCY_HZ;

/// 有任务等待输入时，每 10 毫秒检查一次串口。
const INPUT_PERIOD: u64 = 100_000;

/// 当前时间片结束的绝对拍数。
static QUANTUM: AtomicU64 = AtomicU64::new(INFINITE);

/// 时钟中断发现时间片已用完时置位，等返回用户态前再真正换人。
static EXPIRED: AtomicBool = AtomicBool::new(false);

/// 下一次检查串口的绝对拍数。
static NEXT_INPUT: AtomicU64 = AtomicU64::new(INFINITE);

/// 根据当前时间片、睡眠期限和串口检查时刻，预约下一次时钟中断。
fn arm_event() {
    let now = time::now();
    let quantum = QUANTUM.load(Ordering::Relaxed);

    let mut input = NEXT_INPUT.load(Ordering::Relaxed);

    if !task::has_input_waiters() {
        input = INFINITE;
    } else if input == INFINITE {
        input = now
            .checked_add(INPUT_PERIOD)
            .expect("串口检查时刻溢出");
    }

    NEXT_INPUT.store(input, Ordering::Relaxed);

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

/// 选中一个任务时调用。只有时钟中断源已经打开时才设置新时间片。
pub fn begin_user_quantum() {
    let enabled: usize;
    unsafe {
        core::arch::asm!("csrr {}, sie", out(reg) enabled, options(nostack));
    }

    if enabled & 32 == 0 {
        return;
    }

    let deadline = time::now()
        .checked_add(QUANTUM_TICKS)
        .expect("时间片截止时刻溢出");

    QUANTUM.store(deadline, Ordering::Relaxed);
    EXPIRED.store(false, Ordering::Relaxed);
    arm_event();
}

/// 任务让出、睡眠或退出时调用：撤掉本轮时间片，但仍保留其他任务的睡眠期限。
pub fn end_user_quantum() {
    QUANTUM.store(INFINITE, Ordering::Relaxed);
    EXPIRED.store(false, Ordering::Relaxed);
    arm_event();
}

/// 收到时钟中断时调用：唤醒到期的睡眠任务，检查串口，再看时间片是否到期。
pub fn timer() {
    let now = time::now();

    let mut woke = task::wake_due(now);

    let input = NEXT_INPUT.load(Ordering::Relaxed);
    if input != INFINITE && time::reached(now, input) {
        NEXT_INPUT.store(INFINITE, Ordering::Relaxed);
        woke += usize::from(crate::stdio::poll_stdin());
    }

    let quantum = QUANTUM.load(Ordering::Relaxed);
    if task::current_id().is_some()
        && quantum != INFINITE
        && time::reached(now, quantum)
    {
        EXPIRED.store(true, Ordering::Relaxed);
        QUANTUM.store(INFINITE, Ordering::Relaxed);
    }

    if task::current_id().is_none() && woke > 0 {
        time::set_absolute(INFINITE).expect("无法取消空闲时钟");
    } else {
        arm_event();
    }
}

/// 返回用户态前检查是否需要抢占。
pub fn before_user_return() {
    if EXPIRED.swap(false, Ordering::Relaxed) {
        task::yield_current();
    }
}

/// 打开时钟抢占，并允许用户程序读取 time 计数器。
pub fn enable_preemption() {
    unsafe {
        core::arch::asm!(
            "csrci sstatus, 2",
            "csrsi scounteren, 2",
            "csrs sie, {}",
            in(reg) 32usize,
        );
    }
}

/// sleep 系统调用。request 指向 16 字节请求，remainder 为零或指向
/// 16 字节剩余时间输出。成功返回 0，失败返回正错误号。
pub fn sleep(request: usize, remainder: usize) -> Result<usize, i64> {
    let Some(space) = task::current_space() else {
        return Err(abi::EFAULT);
    };

    // 先检查整个请求可读，再检查可选的剩余时间输出可写。
    task::validate_user_read(space, request, 16)?;
    if remainder != 0 {
        task::validate_user_write(space, remainder, 16)?;
    }

    let mut bytes = [0u8; 16];
    task::copy_from_user(space, request, &mut bytes)?;

    let seconds = i64::from_le_bytes(bytes[..8].try_into().unwrap());
    let nanoseconds = i64::from_le_bytes(bytes[8..].try_into().unwrap());

    if seconds < 0
        || !(0..NANOS_PER_SECOND as i64).contains(&nanoseconds)
    {
        return Err(abi::EINVAL);
    }

    // 零时长立即成功，不进入等待。
    if seconds == 0 && nanoseconds == 0 {
        return Ok(0);
    }

    let deadline = time::absolute_deadline(
        time::now(),
        seconds as u64,
        nanoseconds as u32,
    )
    .ok_or(abi::EOVERFLOW)?;

    // 在这里离开就绪队列，等时钟到期并重新轮到本任务后返回。
    task::sleep_current(deadline);

    // 正常睡满后剩余时间为零。只有真正睡过以后才写回。
    if remainder != 0 {
        let space = task::current_space().ok_or(abi::EFAULT)?;
        task::copy_to_user(space, remainder, &[0u8; 16])?;
    }

    Ok(0)
}