//! 多个任务槽、就绪队列与轮转调度。

use crate::elf_loader::LoadedProgram;
use crate::runtime::KernelCell;
use alloc::collections::VecDeque;
use core::ffi::c_void;

/// 同时容纳的任务数。退出后等待 `join` 的任务仍占一个槽。
const CAPACITY: usize = 4;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct TaskContext {
    pub ra: usize,
    pub sp: usize,
    pub s: [usize; 12],
}

#[repr(C, align(16))]
struct TrapStack([u8; 16384]);

const _: () = assert!(core::mem::size_of::<TaskContext>() == 112);

unsafe extern "C" {
    pub fn switch_context(from: *mut TaskContext, to: *const TaskContext);
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 所有任务槽都已占用。
    Full,
    /// 下一个任务号超出有符号 64 位正整数范围。
    IdExhausted,
    /// 嵌套运行任务。
    AlreadyRunning,
    /// 任务不存在或已被回收。
    NotJoinable,
    /// 当前没有可运行的任务。
    NoRunnable,
    /// 装载后、入队前的回调拒绝创建，携带它报告的正错误号。
    Commit(i64),
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
enum TaskState {
    Runnable,
    Running,
    Sleeping,
    Exited,
}

#[derive(Clone, Copy, Eq, PartialEq)]
enum Wait {
    None,
    Timer(u64),
    Input,
    Queue(u64),
}

struct Task {
    id: u64,
    program: LoadedProgram,
    state: TaskState,
    wait: Wait,
    terminal: Option<(i32, u32)>,
    context: TaskContext,
    trap_stack: TrapStack,
    started: bool,
    /// 为真时退出后保留结果等待 join；spawn 创建的子任务默认退出后自动回收。
    retain_until_join: bool,
}

struct Scheduler {
    slots: [Option<Task>; CAPACITY],
    /// 只保存就绪任务的槽下标，队首是下一次要运行的任务。
    ready: VecDeque<usize>,
    /// 当前持有处理器的任务槽下标；回到调度器时为 None。
    current: Option<usize>,
    next_id: u64,
    /// 保存内核调用者（调度器）的现场，用来从任务切回调度器。
    boot: TaskContext,
    started: bool,
}

impl Scheduler {
    /// 是否还有处于睡眠状态的任务。
    fn has_sleepers(&self) -> bool {
        self.slots
            .iter()
            .flatten()
            .any(|task| task.state == TaskState::Sleeping)
    }
}

static SCHEDULER: KernelCell<Scheduler> = KernelCell::new(Scheduler {
    slots: [const { None }; CAPACITY],
    ready: VecDeque::new(),
    current: None,
    next_id: 1,
    boot: TaskContext {
        ra: 0,
        sp: 0,
        s: [0; 12],
    },
    started: false,
});

unsafe extern "C" {
    fn task_enter_user(
        satp: usize,
        entry: usize,
        sp: usize,
        trap_top: usize,
        argc: usize,
    );
}

extern "C" fn task_first_entry() -> ! {
    let (space, entry, user_sp, trap_top, argc) = SCHEDULER.with(|state| {
        let slot = state.current.expect("首次进入的任务仍在运行");
        let task = state.slots[slot].as_ref().unwrap();
        let top = unsafe {
            task.trap_stack
                .0
                .as_ptr()
                .add(core::mem::size_of::<TrapStack>()) as usize
        };
        (
            task.program.space,
            task.program.entry,
            task.program.initial_sp,
            top,
            task.program.argc,
        )
    });

    let Some(satp) = crate::space_satp(space) else {
        loop {
            core::hint::spin_loop();
        }
    };

    unsafe {
        task_enter_user(satp, entry, user_sp, trap_top, argc);
    }

    loop {
        core::hint::spin_loop();
    }
}

/// 检查是否还有空任务槽，返回下一个候选任务号。
/// 只有任务真正创建成功后才递增 next_id，装载失败不浪费任务号。
pub fn available_id() -> Result<u64, Error> {
    SCHEDULER.with(|state| {
        if !state.slots.iter().any(|slot| slot.is_none()) {
            return Err(Error::Full);
        }
        if state.next_id > i64::MAX as u64 {
            return Err(Error::IdExhausted);
        }
        Ok(state.next_id)
    })
}

/*
/// 接管已经装载好的程序，登记为就绪任务并排到队尾。
pub fn create_joinable(program: LoadedProgram) -> Result<u64, Error> {
    let id = match available_id() {
        Ok(id) => id,
        Err(err) => {
            // 任务尚未进入任务表，由创建者负责回收程序占用的页。
            let _ = program.release();
            return Err(err);
        }
    };

    SCHEDULER.with(|state| {
        let slot = state
            .slots
            .iter()
            .position(|slot| slot.is_none())
            .unwrap();
        state.slots[slot] = Some(Task {
            id,
            program,
            state: TaskState::Runnable,
            wait: Wait::None,
            terminal: None,
            context: TaskContext {
                ra: 0,
                sp: 0,
                s: [0; 12],
            },
            trap_stack: TrapStack([0; 16384]),
            started: false,
        });
        state.next_id += 1;
        state.ready.push_back(slot);
    });

    Ok(id)
}
*/

fn enqueue_loaded(
    program: LoadedProgram,
    id: u64,
    retain_until_join: bool,
) -> u64 {
    SCHEDULER.with(|state| {
        let slot = state
            .slots
            .iter()
            .position(|slot| slot.is_none())
            .expect("创建前已确认有空任务槽");
        state.slots[slot] = Some(Task {
            id,
            program,
            state: TaskState::Runnable,
            wait: Wait::None,
            terminal: None,
            context: TaskContext {
                ra: 0,
                sp: 0,
                s: [0; 12],
            },
            trap_stack: TrapStack([0; 16384]),
            started: false,
            retain_until_join,
        });
        state.next_id += 1;
        state.ready.push_back(slot);
    });
    id
}

/// 接管已经装载好的程序，登记为就绪任务并排到队尾。
pub fn create_joinable(program: LoadedProgram) -> Result<u64, Error> {
    let id = match available_id() {
        Ok(id) => id,
        Err(err) => {
            // 任务尚未进入任务表，由创建者负责回收程序占用的页。
            let _ = program.release();
            return Err(err);
        }
    };
    Ok(enqueue_loaded(program, id, true))
}

/// 装载完成后先执行 `commit(child)`，成功后才把任务放入就绪队列。
/// `commit` 失败时释放程序资源，不推进任务号，也不留下半提交状态。
pub fn create_transaction(
    program: LoadedProgram,
    commit: impl FnOnce(u64) -> Result<(), i64>,
) -> Result<u64, Error> {
    let id = match available_id() {
        Ok(id) => id,
        Err(err) => {
            let _ = program.release();
            return Err(err);
        }
    };

    if let Err(rc) = commit(id) {
        let _ = program.release();
        return Err(Error::Commit(rc));
    }

    Ok(enqueue_loaded(program, id, false))
}

/// 返回正在用户态执行或触发系统调用的任务号；内核未执行任务时返回 None。
pub fn current_id() -> Option<u64> {
    SCHEDULER.with(|state| {
        let slot = state.current?;
        let task = state.slots[slot].as_ref()?;
        (task.state == TaskState::Running).then_some(task.id)
    })
}

/// 按任务号借出任务地址空间句柄；任务不存在或已被回收时返回 None。
pub fn address_space(id: u64) -> Option<*mut c_void> {
    SCHEDULER.with(|state| {
        state
            .slots
            .iter()
            .flatten()
            .find(|task| task.id == id)
            .map(|task| task.program.space)
    })
}

/// 从就绪队首取一个任务运行一轮；它主动让出、被抢占、睡眠或退出后回到调用处。
/// 若就绪队列暂时为空但还有睡眠任务，则等待下一次时钟中断。
pub fn run_once() -> Result<(), Error> {
    let (task_satp, task_ctx, boot_ctx) = loop {
        let picked = SCHEDULER.with(
            |state| -> Result<Option<(usize, usize, usize)>, Error> {
                if state.started {
                    return Err(Error::AlreadyRunning);
                }

                let Some(slot) = state.ready.pop_front() else {
                    // 没有就绪任务，但还有睡眠任务时不能直接报错，先等待时钟。
                    if state.has_sleepers() {
                        return Ok(None);
                    }
                    return Err(Error::NoRunnable);
                };

                state.current = Some(slot);
                let boot_ptr = (&raw mut state.boot) as usize;

                let task = state.slots[slot].as_mut().unwrap();
                if !task.started {
                    let top = unsafe {
                        task.trap_stack
                            .0
                            .as_mut_ptr()
                            .add(core::mem::size_of::<TrapStack>()) as usize
                    };
                    task.context = TaskContext {
                        ra: task_first_entry as *const () as usize,
                        sp: top,
                        s: [0; 12],
                    };
                    task.started = true;
                }

                let Some(satp) = crate::space_satp(task.program.space) else {
                    state.current = None;
                    return Err(Error::NoRunnable);
                };

                task.state = TaskState::Running;
                state.started = true;
                Ok(Some((satp, (&raw mut task.context) as usize, boot_ptr)))
            },
        )?;

        match picked {
            Some(value) => break value,
            None => unsafe {
                // 保持 SIE 关闭，只让 STIE 打开。wfi 先等待中断挂起，
                // 再短暂打开 SIE 让处理函数运行，随后关闭 SIE 重新检查队列。
                core::arch::asm!(
                    "wfi",
                    "csrsi sstatus, 2",
                    "csrci sstatus, 2",
                    options(nostack)
                );
            },
        }
    };

    crate::sleep::begin_user_quantum();

    let old_satp: usize;
    unsafe {
        core::arch::asm!("csrr {}, satp", out(reg) old_satp);
    }

    if old_satp != task_satp {
        unsafe {
            core::arch::asm!(
                "csrw satp, {}",
                "sfence.vma zero, zero",
                in(reg) task_satp
            );
        }
    }

    crate::ACTIVE.store(true, core::sync::atomic::Ordering::Release);

    unsafe {
        switch_context(
            boot_ctx as *mut TaskContext,
            task_ctx as *const TaskContext,
        );
    }

    crate::ACTIVE.store(false, core::sync::atomic::Ordering::Release);

    let current_satp: usize;
    unsafe {
        core::arch::asm!("csrr {}, satp", out(reg) current_satp);
        if current_satp != old_satp {
            core::arch::asm!(
                "csrw satp, {}",
                "sfence.vma zero, zero",
                in(reg) old_satp
            );
        }
    }

    SCHEDULER.with(|state| {
        state.started = false;
    });
    reap_exited();

    Ok(())
}


/// 当前任务主动让出：先把自己放回就绪队尾，再切换回调度器。
pub fn yield_current() {
    crate::sleep::end_user_quantum();   // 结束当前时间片
    let (task_ctx, boot_ctx) = SCHEDULER.with(|state| {
        let slot = state.current.take().expect("有任务正在运行");

        let task_ctx = {
            let task = state.slots[slot].as_mut().unwrap();
            task.state = TaskState::Runnable;
            (&raw mut task.context) as usize
        };
        state.ready.push_back(slot);

        (task_ctx, (&raw mut state.boot) as usize)
    });

    unsafe {
        switch_context(
            task_ctx as *mut TaskContext,
            boot_ctx as *const TaskContext,
        );
    }
}

/// 当前任务退出：保存退出结果并永久交回处理器，由 `join` 负责回收。
pub fn finish_current(status: i64, reason: u32) {
    let (task_ctx, boot_ctx, task_id) = SCHEDULER.with(|state| {
        let slot = state.current.take().expect("有任务正在运行");
        let task = state.slots[slot].as_mut().unwrap();
        task.state = TaskState::Exited;
        task.terminal = Some((status as i32, reason));

        (
            (&raw mut task.context) as usize,
            (&raw mut state.boot) as usize,
            task.id,
        )
    });

    let completion_status =
        if reason == crate::abi::MQ_COMPLETION_REASON_NORMAL_EXIT {
            status as i32
        } else {
            crate::abi::SPAWN_TASK_TRAP_COMPLETION_STATUS
        };

    // 先处理输入归属，再投递完成通知，最后清理退出者自己的队列。
    crate::stdio::on_task_exit(task_id);
    crate::mq::complete_task(task_id, completion_status, reason);
    crate::mq::on_task_exit(task_id);
    crate::sleep::end_user_quantum();

    unsafe {
        switch_context(
            task_ctx as *mut TaskContext,
            boot_ctx as *const TaskContext,
        );
    }
}

/// 让当前任务睡到绝对拍数 deadline，暂时离开就绪队列。
/// 到期后由时钟中断放回就绪队尾，轮到它运行时从本次调用返回。
pub fn sleep_current(deadline: u64) {
    let (task_ctx, boot_ctx) = SCHEDULER.with(|state| {
        let slot = state.current.take().expect("有任务正在运行");
        let task = state.slots[slot].as_mut().unwrap();
        task.state = TaskState::Sleeping;
        task.wait = Wait::Timer(deadline);

        ((&raw mut task.context) as usize, (&raw mut state.boot) as usize)
    });

    // 任务已经标记为睡眠，这里重设时钟时会同时考虑它的睡眠期限。
    crate::sleep::end_user_quantum();

    unsafe {
        switch_context(
            task_ctx as *mut TaskContext,
            boot_ctx as *const TaskContext,
        );
    }
}

/// 让当前任务等待标准输入，暂时离开就绪队列。
/// 串口收到字节日志或输入权变更后，由 wake_input 放回就绪队尾。
pub fn block_input() {
    let (task_ctx, boot_ctx) = SCHEDULER.with(|state| {
        let slot = state.current.take().expect("有任务正在运行");
        let task = state.slots[slot].as_mut().unwrap();
        task.state = TaskState::Sleeping;
        task.wait = Wait::Input;

        ((&raw mut task.context) as usize, (&raw mut state.boot) as usize)
    });

    crate::sleep::end_user_quantum();

    unsafe {
        switch_context(
            task_ctx as *mut TaskContext,
            boot_ctx as *const TaskContext,
        );
    }
}
/// 让当前任务等待指定队列，暂时离开就绪队列。
pub fn block_on_queue(queue: u64) {
    let (task_ctx, boot_ctx) = SCHEDULER.with(|state| {
        let slot = state.current.take().expect("有任务正在运行");
        let task = state.slots[slot].as_mut().unwrap();
        task.state = TaskState::Sleeping;
        task.wait = Wait::Queue(queue);

        ((&raw mut task.context) as usize, (&raw mut state.boot) as usize)
    });

    crate::sleep::end_user_quantum();

    unsafe {
        switch_context(
            task_ctx as *mut TaskContext,
            boot_ctx as *const TaskContext,
        );
    }
}

/// 是否还有任务在等待标准输入。
pub fn has_input_waiters() -> bool {
    SCHEDULER.with(|state| {
        state.slots.iter().flatten().any(|task| task.wait == Wait::Input)
    })
}

/// 按任务号叫醒正在等待输入的任务。找到并重新入队时返回 true。
pub fn wake_input(id: u64) -> bool {
    SCHEDULER.with(|state| {
        let slot = state.slots.iter().position(|entry| {
            entry
                .as_ref()
                .is_some_and(|task| task.id == id && task.wait == Wait::Input)
        });

        let Some(slot) = slot else {
            return false;
        };

        {
            let task = state.slots[slot].as_mut().unwrap();
            task.wait = Wait::None;
            task.state = TaskState::Runnable;
        }
        state.ready.push_back(slot);
        true
    })
}
/// 叫醒等待该队列的一个任务。
pub fn wake_one_queue_waiter(queue: u64) -> bool {
    SCHEDULER.with(|state| {
        let slot = state.slots.iter().position(|entry| {
            entry.as_ref().is_some_and(|task| {
                task.state == TaskState::Sleeping
                    && task.wait == Wait::Queue(queue)
            })
        });

        let Some(slot) = slot else {
            return false;
        };

        {
            let task = state.slots[slot].as_mut().unwrap();
            task.wait = Wait::None;
            task.state = TaskState::Runnable;
        }
        state.ready.push_back(slot);
        true
    })
}

/// 叫醒等待该队列的所有任务。
pub fn wake_all_queue_waiters(queue: u64) -> usize {
    SCHEDULER.with(|state| {
        let mut count = 0;

        for slot in 0..CAPACITY {
            let matched = state.slots[slot].as_ref().is_some_and(|task| {
                task.state == TaskState::Sleeping
                    && task.wait == Wait::Queue(queue)
            });

            if matched {
                let task = state.slots[slot].as_mut().unwrap();
                task.wait = Wait::None;
                task.state = TaskState::Runnable;
                state.ready.push_back(slot);
                count += 1;
            }
        }

        count
    })
}

/// 任务号存在且尚未退出时返回 true。
pub fn is_live(id: u64) -> bool {
    SCHEDULER.with(|state| {
        state
            .slots
            .iter()
            .flatten()
            .find(|task| task.id == id)
            .is_some_and(|task| task.state != TaskState::Exited)
    })
}

/// 任务仍在就绪队列中等待首次调度时返回 true。
pub fn is_ready(id: u64) -> bool {
    SCHEDULER.with(|state| {
        state
            .slots
            .iter()
            .flatten()
            .find(|task| task.id == id)
            .is_some_and(|task| task.state == TaskState::Runnable)
    })
}

/// 以本次中断读到的 now 为准，唤醒所有已经到期的睡眠任务并返回个数。
/// 先唤醒等待最久的一个；期限相同时按任务号从小到大。
pub fn wake_due(now: u64) -> usize {
    SCHEDULER.with(|state| {
        let mut count = 0;

        loop {
            let next = state
                .slots
                .iter()
                .enumerate()
                .filter_map(|(slot, entry)| {
                    let task = entry.as_ref()?;
                    let Wait::Timer(deadline) = task.wait else {
                        return None;
                    };
                    crate::time::reached(now, deadline).then_some((
                        slot,
                        now.wrapping_sub(deadline),
                        task.id,
                    ))
                })
                .max_by(|a, b| {
                    a.1.cmp(&b.1).then_with(|| b.2.cmp(&a.2))
                });

            let Some((slot, _, _)) = next else {
                break;
            };

            {
                let task = state.slots[slot].as_mut().unwrap();
                task.wait = Wait::None;
                task.state = TaskState::Runnable;
            }
            state.ready.push_back(slot);
            count += 1;
        }

        count
    })
}

/// 返回距离 now 最近的睡眠到期拍数；当前没有睡眠任务时返回 None。
pub fn next_sleep_deadline(now: u64) -> Option<u64> {
    SCHEDULER.with(|state| {
        state
            .slots
            .iter()
            .flatten()
            .filter_map(|task| {
                let Wait::Timer(deadline) = task.wait else {
                    return None;
                };
                Some(deadline)
            })
            .min_by_key(|deadline| {
                if crate::time::reached(now, *deadline) {
                    0
                } else {
                    deadline.wrapping_sub(now)
                }
            })
    })
}

/// 当前运行任务的地址空间句柄；没有任务正在运行时返回 None。
pub fn current_space() -> Option<*mut c_void> {
    SCHEDULER.with(|state| {
        let slot = state.current?;
        let task = state.slots[slot].as_ref()?;
        (task.state == TaskState::Running).then_some(task.program.space)
    })
}

/// 连续调度，直到既没有就绪任务，也没有睡眠任务。
pub fn run() -> Result<(), Error> {
    let mut did_any = false;

    loop {
        let (has_ready, has_sleepers) = SCHEDULER.with(|state| {
            (!state.ready.is_empty(), state.has_sleepers())
        });

        if !has_ready && !has_sleepers {
            return if did_any { Ok(()) } else { Err(Error::NoRunnable) };
        }

        run_once()?;
        did_any = true;
    }
}

/// 在调度器栈上回收已退出且不需要等待 join 的任务。
pub fn reap_exited() {
    for slot in 0..CAPACITY {
        let program = SCHEDULER.with(|state| {
            if state.current == Some(slot) {
                return None;
            }
            let task = state.slots[slot].as_ref()?;
            if task.state != TaskState::Exited || task.retain_until_join {
                return None;
            }
            Some(state.slots[slot].take().unwrap().program)
        });
        if let Some(program) = program {
            assert_eq!(program.release(), 0, "回收退出任务地址空间失败");
        }
    }
}

/// 等待指定任务结束并回收其地址空间。
pub fn join(id: u64) -> Result<(i32, u32), Error> {
    let previous = SCHEDULER.with(|state| {
        let task = state
            .slots
            .iter_mut()
            .flatten()
            .find(|task| task.id == id)
            .ok_or(Error::NotJoinable)?;
        Ok(core::mem::replace(&mut task.retain_until_join, true))
    })?;

    loop {
        let result =
            SCHEDULER.with(|state| -> Result<Option<(i32, u32)>, Error> {
                let task = state
                    .slots
                    .iter_mut()
                    .flatten()
                    .find(|task| task.id == id)
                    .ok_or(Error::NotJoinable)?;
                if task.terminal.is_some() {
                    task.retain_until_join = false;
                }
                Ok(task.terminal)
            })?;

        if let Some(result) = result {
            reap_exited();
            return Ok(result);
        }

        if let Err(error) = run_once() {
            SCHEDULER.with(|state| {
                if let Some(task) = state
                    .slots
                    .iter_mut()
                    .flatten()
                    .find(|task| task.id == id)
                {
                    task.retain_until_join = previous;
                }
            });
            return Err(error);
        }
    }
}

/// 检查用户态读缓冲区整个范围都有 U 和 R 权限。
/// 返回正错误号：75 表示地址加法溢出，14 表示越界、缺页或不可读。
pub fn validate_user_read(
    space: *mut core::ffi::c_void,
    address: usize,
    count: usize,
) -> Result<(), i64> {
    if count == 0 {
        return Ok(());
    }

    let Some(end) = address.checked_add(count) else {
        return Err(crate::abi::EOVERFLOW);
    };

    if address < 0x10000 || end > 0x3fffff_0000 {
        return Err(crate::abi::EFAULT);
    }

    let mut page = address & !4095;
    while page < end {
        let mut mapping = crate::lab_api::OslabMapping {
            physical: 0,
            permissions: 0,
            page_bytes: 0,
        };

        let rc = unsafe {
            crate::oslab_space_lookup(
                space,
                page as u64,
                &raw mut mapping,
            )
        };
        if rc != 0 {
            return Err(crate::abi::EFAULT);
        }

        // 必须允许用户访问且允许读取。
        if mapping.permissions & 8 == 0 || mapping.permissions & 1 == 0 {
            return Err(crate::abi::EFAULT);
        }

        page += 4096;
    }

    Ok(())
}

/// 检查用户态写缓冲区整个范围都有 U 和 W 权限。
pub fn validate_user_write(
    space: *mut core::ffi::c_void,
    address: usize,
    count: usize,
) -> Result<(), i64> {
    if count == 0 {
        return Ok(());
    }

    let Some(end) = address.checked_add(count) else {
        return Err(crate::abi::EOVERFLOW);
    };

    if address < 0x10000 || end > 0x3fffff_0000 {
        return Err(crate::abi::EFAULT);
    }

    let mut page = address & !4095;
    while page < end {
        let mut mapping = crate::lab_api::OslabMapping {
            physical: 0,
            permissions: 0,
            page_bytes: 0,
        };

        let rc = unsafe {
            crate::oslab_space_lookup(
                space,
                page as u64,
                &raw mut mapping,
            )
        };
        if rc != 0 {
            return Err(crate::abi::EFAULT);
        }

        // 必须允许用户访问且允许写入。
        if mapping.permissions & 8 == 0 || mapping.permissions & 2 == 0 {
            return Err(crate::abi::EFAULT);
        }

        page += 4096;
    }

    Ok(())
}

/// 从用户地址 address 复制 out.len() 字节到内核缓冲区。
pub fn copy_from_user(
    space: *mut core::ffi::c_void,
    address: usize,
    out: &mut [u8],
) -> Result<(), i64> {
    let copied = crate::oslab_space_copy_in(
        space,
        out.as_mut_ptr().cast(),
        address as u64,
        out.len() as u64,
    );

    if copied == out.len() as i64 {
        Ok(())
    } else if copied == -(crate::abi::EOVERFLOW as i64) {
        Err(crate::abi::EOVERFLOW)
    } else {
        Err(crate::abi::EFAULT)
    }
}

/// 把内核缓冲区 data 复制到用户地址 address。
pub fn copy_to_user(
    space: *mut core::ffi::c_void,
    address: usize,
    data: &[u8],
) -> Result<(), i64> {
    let copied = crate::oslab_space_copy_out(
        space,
        address as u64,
        data.as_ptr().cast(),
        data.len() as u64,
    );

    if copied == data.len() as i64 {
        Ok(())
    } else if copied == -(crate::abi::EOVERFLOW as i64) {
        Err(crate::abi::EOVERFLOW)
    } else {
        Err(crate::abi::EFAULT)
    }
}

/// 把当前任务用户地址 address 起的 count 字节写到串口。
/// `fd` 1 或 2 都写串口；成功返回实际字节数，失败返回正错误号。
pub fn write(fd: usize, address: usize, count: usize) -> Result<usize, i64> {
    if fd != 1 && fd != 2 {
        return Err(crate::abi::EBADF);
    }
    if count == 0 {
        return Ok(0);
    }

    let space = SCHEDULER.with(|state| {
        let slot = state.current?;
        let task = state.slots[slot].as_ref()?;
        (task.state == TaskState::Running).then_some(task.program.space)
    });

    let Some(space) = space else {
        return Err(crate::abi::EFAULT);
    };

    // 先检查完整范围，任何一页不可读都不能先输出前面的字节。
    validate_user_read(space, address, count)?;

    let mut buffer = [0u8; 128];
    let mut done = 0usize;

    while done < count {
        let n = (count - done).min(buffer.len());

        let copied = unsafe {
            crate::oslab_space_copy_in(
                space,
                buffer.as_mut_ptr().cast(),
                (address + done) as u64,
                n as u64,
            )
        };
        if copied != n as i64 {
            return Err(if copied == -(crate::abi::EOVERFLOW as i64) {
                crate::abi::EOVERFLOW
            } else {
                crate::abi::EFAULT
            });
        }

        for &byte in &buffer[..n] {
            crate::oslab_uart_put(byte);
        }

        done += n;
    }

    Ok(count)
}