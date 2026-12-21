//! 调度器和每个任务各有一份内核现场。找一找两处 oslab_task_switch，
//! 沿着它们的两个参数，就能追到一次 yield 从哪张栈出发、在哪张栈上返回。

use crate::runtime::KernelCell;
use crate::{elf_loader::LoadedProgram, sv39::Space};
use alloc::collections::VecDeque;
use core::arch::{asm, global_asm};
global_asm!(include_str!("task_switch.S"));

/// 同时占用的任务槽数上限。退出后仍在等 `join` 的任务也占一个槽。
const CAPACITY: usize = 4;
/// 每个任务的内核栈大小，单位为字节。32 KiB 中同时保留陷阱帧和未返回的内核调用。
const STACK_SIZE: usize = 32 * 1024;

/// 换栈时保存的内核调用现场。字段顺序对应 `task_switch.S` 中的 `sd` 和 `ld`。
/// 用户寄存器保留在任务栈上的陷阱帧里，因此这里只需保存返回点、栈和跨调用保持的寄存器。
#[repr(C)]
struct KernelContext {
    /// `ret` 要跳到的内核地址。首次进入预设的函数，以后回到换栈指令序列的调用处。
    ra: usize,
    /// 与 `ra` 配套的内核栈指针。恢复后原来的局部变量仍在原处。
    sp: usize,
    /// 按调用约定由被调函数保持的 `s0` 到 `s11`，每项占 8 字节。
    s: [usize; 12],
}

/// 在编译期核对汇编访问的布局。前两个双字保存 `ra` 和 `sp`，从偏移 16 起保存 `s0` 到 `s11`。
const _: () = {
    assert!(size_of::<KernelContext>() == 112);
    assert!(core::mem::offset_of!(KernelContext, ra) == 0);
    assert!(core::mem::offset_of!(KernelContext, sp) == 8);
    assert!(core::mem::offset_of!(KernelContext, s) == 16);
};

impl KernelContext {
    /// 调用者第一次切出以前的空保存区。汇编写入有效返回点和栈指针后才能恢复。
    const EMPTY: Self = Self {
        ra: 0,
        sp: 0,
        s: [0; 12],
    };

    /// 为尚未运行的任务构造第一份内核现场。`entry` 是不会返回的内核入口，
    /// `top` 是 16 字节对齐的内核栈顶。第一次恢复也执行 `ret`，借它跳到 `entry`。
    fn entry(entry: extern "C" fn() -> !, top: usize) -> Self {
        // 把函数地址作为返回地址。尚无上一次调用需要保留的寄存器，统一从零开始。
        Self {
            ra: entry as *const () as usize,
            sp: top,
            s: [0; 12],
        }
    }
}

unsafe extern "C" {
    /// 把当前内核现场写入 `old`，再从 `next` 恢复另一张栈。原现场被重新选中时本次调用才返回。
    ///
    /// # Safety
    /// 两块保存区必须独立、对齐，在汇编使用期间保持地址有效。`old` 可写，`next` 已初始化，
    /// 其中的返回点和栈须在当前页表下可用。换栈前关中断并结束对任务表的借用。
    fn oslab_task_switch(old: *mut KernelContext, next: *const KernelContext);

    /// 用 `sret` 开始执行用户代码。`entry` 写入 `sepc`，`sp` 装入用户栈指针。
    /// `argc` 放进 a0，a1 取 `sp + 8` 指向参数表。此函数不返回。
    ///
    /// # Safety
    /// 调用前激活本任务的页表，确保用户入口、初始栈和参数布局有效。`kernel_sp` 必须是
    /// 当前任务的内核栈顶，汇编将它放入 `sscratch`，供下一次陷入换栈使用。
    fn oslab_task_enter(entry: usize, sp: usize, kernel_sp: usize, argc: usize) -> !;
}

/// 已占用任务槽的执行状态。空槽由 `Option::None` 单独表示。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum TaskState {
    /// 排在就绪队列中，等待下一次分配处理器。
    Runnable,
    /// 持有处理器，也包括内核为它处理系统调用的时间。
    Running,
    /// 暂时离开就绪队列，具体在等什么由 `Wait` 记录。
    Sleeping,
    /// 退出结果已经写好，任务只能等待回收。
    Exited,
}

/// 创建、运行或等待任务时可能遇到的错误。`kernel_api` 将其转换为 S 态接口的负错误码。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 没有空槽。尚未被回收的退出任务仍占着位置。
    Full,
    /// 下一个编号超出有符号 64 位正整数范围，避免和错误码混淆。
    IdExhausted,
    /// 试图嵌套运行，可能覆盖调用者仍在使用的现场。
    AlreadyRunning,
    /// 找不到这个任务号，可能未创建，也可能已经回收。
    NotJoinable,
    /// 开始运行时没有可执行的任务。若还有等待者，调度器会先等它醒来。
    NoRunnable,
    /// 装载后、入队前的回调拒绝创建。携带它报告的正错误号。
    Commit(i64),
}

/// 任务被挂起的原因。只有匹配的事件能让它重新入队。
#[derive(Clone, Copy, Eq, PartialEq)]
enum Wait {
    /// 没有等待事件，唤醒后也回到这个值。
    None,
    /// 等待 `time` 硬件计数器到达给定的绝对拍数。
    Timer(u64),
    /// 等待接收消息。具体队列与等待者的关系由 `mq` 维护。
    Queue,
    /// 等标准输入可读，或输入归属变更使原请求失效。
    Input,
}

/// 一次成功创建所拥有的程序和执行状态。任务交出处理器后，记录仍保留到最终回收。
struct Task {
    /// 本次启动内从 1 开始分配的身份编号，复用槽时会换新号。
    id: u64,
    /// 是否可调度、可唤醒或可回收，以此状态为准。
    state: TaskState,
    /// 退出时保存给 `join` 的状态和原因。正常退出原因为 1，用户异常为 2，运行中为 `None`。
    terminal: Option<(i32, u32)>,
    /// 为真时保留退出结果和关联资源，直到 `join` 允许回收。
    retain_until_join: bool,
    /// 下一次调入时恢复的内核现场，与任务专用的内核栈配套。
    context: KernelContext,
    /// 阻塞时匹配唤醒事件，其他时候为 `Wait::None`。
    wait: Wait,
    /// 任务拥有的私有地址空间和初次进入 U 态时所需的寄存器值。
    program: LoadedProgram,
}

/// 独立的内核栈。内部字节数组以 16 字节对齐，使用高地址一端作为初始栈顶。
#[repr(align(16))]
struct Stack([u8; STACK_SIZE]);

/// 每个槽独占一张内核栈，静态分配使栈地址在换出、重新调入期间保持不变。
static mut STACKS: [Stack; CAPACITY] = [const { Stack([0; STACK_SIZE]) }; CAPACITY];

/// 返回槽 `slot` 对应的内核栈起始地址，向上加 `STACK_SIZE` 才是栈顶。
/// 用裸指针取地址，避免为仍有活动帧的整张栈创建可变引用。下标超出容量会触发边界检查。
fn stack_base(slot: usize) -> *mut u8 {
    // 先选槽，再通过元组字段 .0 取得数组首地址。cast 只改变指针类型。
    unsafe { (&raw mut STACKS[slot].0).cast() }
}

/// 单核调度器。任务号标识一次创建，槽号只用于当前任务表和队列的内部寻址。
struct Scheduler {
    /// 按固定下标存放任务，`None` 表示可重新分配。
    slots: [Option<Task>; CAPACITY],
    /// 队中只存就绪任务的槽下标。取队首运行，让出或被唤醒时追加到队尾。
    ready: VecDeque<usize>,
    /// 当前运行任务的槽下标。控制权回到调度器时为 `None`。
    current: Option<usize>,
    /// 下一次创建成功要发的任务号。只递增，不随任务回收而回退。
    next_id: u64,
    /// 保存 `run` 或 `run_once` 调用者的现场，用来切回调度器。
    boot: KernelContext,
    /// 进入调度循环至返回期间为真，拒绝覆盖外层调用现场的嵌套运行。
    started: bool,
}

/// 单核调度表，操作期间关闭 SIE。换栈、等待中断或调用可能重入的函数前，
/// 必须先走出 `with`，以便另一条路径能重新借用同一张表。
static SCHEDULER: KernelCell<Scheduler> = KernelCell::new(Scheduler {
    slots: [const { None }; CAPACITY],
    ready: VecDeque::new(),
    current: None,
    next_id: 1,
    boot: KernelContext::EMPTY,
    started: false,
});

impl Scheduler {
    /// 借用已占用的 `slot` 中的任务，返回可修改的记录。下标越界或指向空槽都说明调度状态有误。
    fn task(&mut self, slot: usize) -> &mut Task {
        // as_mut 只借出槽内记录，不会像 take 那样把任务移走。
        self.slots[slot].as_mut().unwrap()
    }

    /// 按任务号 `id` 返回可变记录，包括未回收的退出任务。`flatten` 跳过空槽，没有匹配就返回 `None`。
    fn find(&mut self, id: u64) -> Option<&mut Task> {
        // 迭代器保留可变借用，find 一旦匹配编号，就能原地修改那个任务。
        self.slots.iter_mut().flatten().find(|t| t.id == id)
    }

    /// 返回第一个空槽的下标，仅查询，不占用。所有槽都已分配时返回 `None`。
    fn free_slot(&self) -> Option<usize> {
        // position 返回第一个匹配位置，刚好能同时用作任务表和内核栈数组的下标。
        self.slots.iter().position(Option::is_none)
    }

    /// 若仍有任务等待事件则返回真。就绪队列为空时用它区分暂时空闲和运行结束。
    fn has_sleepers(&self) -> bool {
        self.slots
            .iter()
            // 只要有一个占用中的槽处于阻塞状态就能结束查找。
            .any(|s| s.as_ref().is_some_and(|t| t.state == TaskState::Sleeping))
    }
}

/// 检查空槽，返回可用的候选任务号。没有空槽报 `Full`，编号用尽报 `IdExhausted`。
/// 空槽可以复用，任务号只发一次。直到创建成功才递增计数，装载失败不会浪费编号。
pub fn available_id() -> Result<u64, Error> {
    SCHEDULER.with(|state| {
        state.free_slot().ok_or(Error::Full)?;
        // 用户接口用负数表示错误，成功的编号要能装进正的 i64。
        if state.next_id > i64::MAX as u64 {
            return Err(Error::IdExhausted);
        }
        Ok(state.next_id)
    })
}

/// 接管已装载的 `program`，成功返回非零任务号。退出后保留结果，等待 `join` 取走。
/// 槽满或编号用尽时释放程序资源并返回相应错误。
pub fn create_joinable(program: LoadedProgram) -> Result<u64, Error> {
    // 内核直接创建无需移交前台，回调总是成功。最后的 true 要求保留退出结果。
    create_inner(program, |_| Ok(()), true)
}

/// 为 `spawn` 创建退出后可自动回收的任务。`program` 已装好，`commit` 接收候选任务号，
/// 先预约完成通知，再移交前台。两步都成功后才把孩子放进就绪队列并返回新号。
/// 检查或回调失败时释放程序并返回错误，回调须自行保证失败不留下部分交接。
pub fn create_transaction(
    program: LoadedProgram,
    commit: impl FnOnce(u64) -> Result<(), i64>,
) -> Result<u64, Error> {
    // 把前台交接交给回调。false 允许子任务在发布退出通知后自动回收。
    create_inner(program, commit, false)
}

/// 把 `program` 交给一个新任务。`commit` 在入队前至多运行一次，不能在其中创建其他任务。
/// `joinable` 决定退出后是否保留结果。成功返回新号，检查或回调失败时回收程序并返回错误。
fn create_inner(
    program: LoadedProgram,
    commit: impl FnOnce(u64) -> Result<(), i64>,
    joinable: bool,
) -> Result<u64, Error> {
    // commit 可能唤醒原来的前台任务，它自己也要查调度表。
    let prepared = (|| {
        let id = available_id()?;
        commit(id).map_err(Error::Commit)?;
        Ok(id)
    })();
    let id = match prepared {
        Ok(id) => id,
        Err(e) => {
            // 所有权还没交给任务槽，须由创建者收回程序页和页表。
            program.release().expect("回收未能启动的程序");
            return Err(e);
        }
    };
    SCHEDULER.with(|state| {
        // 单核上此处尚未切出，刚才检查过的空槽仍然可用。
        let slot = state.free_slot().unwrap();
        let top = stack_base(slot) as usize + STACK_SIZE;
        state.slots[slot] = Some(Task {
            id,
            state: TaskState::Runnable,
            terminal: None,
            retain_until_join: joinable,
            context: KernelContext::entry(task_entry, top),
            wait: Wait::None,
            program,
        });
        // 直到初始现场和程序都齐备才发布任务号并入队。
        state.next_id += 1;
        state.ready.push_back(slot);
        Ok(id)
    })
}

/// 返回此刻持有处理器的任务号。若调度器正选取任务或空闲等待则返回 `None`。
pub fn current_id() -> Option<u64> {
    // 两个问号依次处理没有当前下标和槽中没有任务两种情况，不把借用带出闭包。
    SCHEDULER.with(|state| Some(state.slots[state.current?].as_ref()?.id))
}

/// 按任务号 `id` 返回此刻的状态副本。已退出仍可查询，未创建或已回收则为 `None`。
pub fn state_of(id: u64) -> Option<TaskState> {
    // map 只复制状态枚举。找不到记录时保留 None，和 Exited 区分开。
    SCHEDULER.with(|state| state.find(id).map(|t| t.state))
}

/// 只有 `id` 对应的任务还能运行或被唤醒时才返回真。已退出但尚未 `join` 的任务仍然占槽，
/// 不能再用它的身份执行操作。
pub fn is_live(id: u64) -> bool {
    // 仅仅找到记录还不够，必须排除 Exited。
    matches!(
        state_of(id),
        Some(TaskState::Runnable | TaskState::Running | TaskState::Sleeping)
    )
}

/// 按任务号 `id` 借出 S 态地址空间句柄。查无此号时返回 `None`。
/// 可以在退出后、回收前检查程序最后写的内容。借用者不能销毁空间，任务回收后句柄立即失效。
pub fn address_space(id: u64) -> Option<*mut core::ffi::c_void> {
    SCHEDULER.with(|state| {
        let task = state.find(id)?;
        // 取 Box 所指对象的地址。外层任务记录仍持有它，裸指针不会延长生命周期。
        Some((&raw mut *task.program.space as *mut Space).cast())
    })
}

/// 让 `action` 短暂访问当前程序，例如调整 `brk`，返回闭包的结果。
/// 必须有正在运行的任务。借用期间不能换栈或再次借用任务表。
pub(crate) fn with_current_program<T>(action: impl FnOnce(&mut LoadedProgram) -> T) -> T {
    SCHEDULER.with(|state| {
        // 调用者必须处在任务上下文。空闲调度器没有可供访问的当前程序。
        let slot = state.current.expect("当前程序仍在运行");
        action(&mut state.task(slot).program)
    })
}

/// 让 `action` 只读访问当前任务的地址空间，返回闭包的结果。
/// 只能在任务运行中调用，闭包完成前不得换栈或再次借用任务表。
pub fn with_current_space<T>(action: impl FnOnce(&Space) -> T) -> T {
    // 仅把空间的共享引用交给回调，闭包返回时一并结束外层的程序借用。
    with_current_program(|program| action(&program.space))
}

/// 等待任务 `id` 并回收它，成功返回状态和原因。一次只调度一轮，目标退出即可取结果，即使别的任务还在循环。
/// 未知或已回收的编号报 `NotJoinable`，无法继续运行时将调度错误交给调用者。
pub fn join(id: u64) -> Result<(i32, u32), Error> {
    // spawn 的孩子平时自动回收。有人等它时先留住，若等待失败要恢复原来的决定。
    let previous = SCHEDULER.with(|state| {
        let task = state.find(id).ok_or(Error::NotJoinable)?;
        Ok(core::mem::replace(&mut task.retain_until_join, true))
    })?;
    loop {
        // 先复制已保存的终态，再解除保留。此后回收可以清空整个任务槽。
        let result = SCHEDULER.with(|state| {
            let task = state.find(id).ok_or(Error::NotJoinable)?;
            if task.terminal.is_some() {
                task.retain_until_join = false;
            }
            Ok(task.terminal)
        })?;
        if let Some(result) = result {
            reap_exited();
            return Ok(result);
        }
        // 未能继续调度时撤销本次等待造成的改动，保持原有的自动回收策略。
        if let Err(error) = run_once() {
            SCHEDULER.with(|state| {
                state.find(id).expect("等待中的任务").retain_until_join = previous;
            });
            return Err(error);
        }
    }
}

/// 在调度器栈上回收已经退出且无须再等 `join` 的任务，归还用户页和页表并清空内核栈。
/// 若当前栈或根表仍属于退出任务，立即停止，防止擦掉返回地址或正在使用的映射。
pub fn reap_exited() {
    // 回收过程中不换栈、不切换页表，读取一次实际的 sp 和 satp 即可检查所有槽。
    let sp: usize;
    let satp: usize;
    unsafe {
        asm!("mv {}, sp", out(reg) sp, options(nostack));
        asm!("csrr {}, satp", out(reg) satp, options(nostack))
    };
    for slot in 0..CAPACITY {
        let program = SCHEDULER.with(|state| {
            let task = state.slots[slot].as_ref()?;
            if state.current == Some(slot)
                || task.state != TaskState::Exited
                || task.retain_until_join
            {
                return None;
            }
            let low = stack_base(slot) as usize;
            assert!(sp < low || sp >= low + STACK_SIZE, "还在退出任务的栈上");
            // satp 低 44 位是根表物理页号，根地址先右移 12 位才能比较。
            assert_ne!(
                satp & ((1usize << 44) - 1),
                task.program.space.root >> 12,
                "退出任务的页表仍在使用"
            );
            Some(state.slots[slot].take()?.program)
        });
        // 取出程序后，任务表借用已经结束。确认栈不再使用，才可以把旧内容清零。
        if let Some(program) = program {
            program.release().expect("归还退出任务的用户页和页表");
            unsafe { stack_base(slot).write_bytes(0, STACK_SIZE) };
        }
    }
}

/// 连续调度到没有就绪和等待任务，成功返回 `Ok(())`。需要 `join` 的退出结果仍保留。
/// 重入报 `AlreadyRunning`，起初既无就绪任务也无等待者报 `NoRunnable`。
pub fn run() -> Result<(), Error> {
    // 关闭单轮限制。一个任务让出处理器后，调度器会接着取下一个任务。
    run_mode(false)
}

/// 等到有任务就绪，运行到它下一次让出、阻塞、被抢占或退出，成功返回 `Ok(())`。
/// 重入报 `AlreadyRunning`，开始时没有就绪或等待任务报 `NoRunnable`。
pub fn run_once() -> Result<(), Error> {
    // 单轮从选中任务算起，等候就绪期间的空闲中断不会提前结束这一轮。
    run_mode(true)
}

/// `single_round` 为真时只等一个任务交回一次处理器，为假时持续调度到全部结束。
/// 返回 `Ok(())` 表示所需轮次完成。拒绝调度重入或在没有任务可运行、可等候时启动。
fn run_mode(single_round: bool) -> Result<(), Error> {
    SCHEDULER.with(|state| {
        // 只有一份 boot 现场，嵌套调用会覆盖外层返回点。
        if state.started {
            return Err(Error::AlreadyRunning);
        }
        if state.ready.is_empty() && !state.has_sleepers() {
            return Err(Error::NoRunnable);
        }
        state.started = true;
        Ok(())
    })?;
    loop {
        let next = SCHEDULER.with(|state| state.ready.pop_front());
        // 队列空时先恢复启动页表。只要还有阻塞者，就不能当作所有任务已结束。
        let Some(slot) = next else {
            unsafe { crate::sv39::activate_boot() };
            if !SCHEDULER.with(|state| state.has_sleepers()) {
                break;
            }
            // 就绪队列空了，可能还有人在等时钟或输入。醒来后短暂打开 SIE，
            // 让中断处理程序把人放回就绪队列。回来时重新取队首。
            // 先在 SIE 关闭时执行 wfi。若提前开中断，唯一的唤醒可能在等待前就已处理完。
            unsafe {
                asm!(
                    "wfi",
                    "csrsi sstatus, 2",
                    "csrci sstatus, 2",
                    options(nostack)
                )
            };
            continue;
        };
        crate::sleep::begin_user_quantum();

        // 记录当前槽和状态，激活新页表。闭包只带出汇编马上要用的两个地址。
        let (boot, next) = SCHEDULER.with(|state| {
            state.current = Some(slot);
            let task = state.slots[slot].as_mut().unwrap();
            task.state = TaskState::Running;
            unsafe { task.program.space.activate() };
            (&raw mut state.boot, &raw const task.context)
        });
        // 两个保存区在静态表的不同位置。关中断，直到汇编用完两个地址，表不会再变。
        // 换到任务栈后，它可以重新借用调度表。等它把 CPU 交回来，才执行下一行。
        unsafe { oslab_task_switch(boot, next) };
        // 到这里已经回到调度器自己的栈，退出任务的栈才能清零。
        reap_exited();
        if single_round {
            break;
        }
    }
    SCHEDULER.with(|state| state.started = false);
    Ok(())
}

/// 从当前任务切回 `run_mode`。调用者已登记就绪、阻塞或退出状态。
/// 下次被选中才会从这里返回，退出任务永远不会再回来。
fn switch_current() {
    // 先撤掉这次时间片。重设时钟还要查调度表，不能放在下面的 with 里面。
    crate::sleep::end_user_quantum();
    let (old, boot) = SCHEDULER.with(|state| {
        let slot = state.current.take().expect("有任务正在运行");
        let task = state.slots[slot].as_mut().unwrap();
        (&raw mut task.context, &raw const state.boot)
    });
    // 和只有一个任务时一样，run_once 返回后，调用者仍然用启动页表。
    unsafe { crate::sv39::activate_boot() };
    // 与 run_mode 中那次切换方向相反。两个地址同样只在汇编换栈时使用。
    unsafe { oslab_task_switch(old, boot) };
}

/// 把自己排到队尾，再切回调度器。即使只有自己，也走同一条恢复路径，重新得到处理器才返回。
pub fn yield_current() {
    SCHEDULER.with(|state| {
        let slot = state.current.unwrap();
        // 先入队再换栈，否则调度器将找不到刚刚让出的任务。
        state.task(slot).state = TaskState::Runnable;
        state.ready.push_back(slot);
    });
    switch_current();
}

/// 让当前任务等待 `wait` 指定的事件。等待期间不入队，唤醒并获调度才返回。
fn block(wait: Wait) {
    SCHEDULER.with(|state| {
        let slot = state.current.unwrap();
        let task = state.task(slot);
        // 切走会重新设定时钟。先登记原因，新的睡眠期限或输入等待才不会被漏掉。
        task.state = TaskState::Sleeping;
        task.wait = wait;
    });
    switch_current();
}

/// 让当前任务睡到 `deadline` 指定的绝对拍数。到期先回就绪队列，轮到本任务时调用才返回。
pub fn sleep_current(deadline: u64) {
    // 把绝对期限保存在等待原因里，设置下一次中断时可直接参与比较。
    block(Wait::Timer(deadline));
}

/// 暂停当前接收者。`_queue` 对应的队列已在 `mq` 记下等待者，这里只记等待消息的状态。
/// 唤醒后接收者还要复查队列是否有效。
pub fn block_current(_queue: u64) {
    // 接收者已经登记在消息队列中。调度器只需辨认可以唤醒它的事件类型。
    block(Wait::Queue);
}

/// 等待标准输入可读或前台易主。恢复后由原来的读操作核对拥有者和待取字节。
pub fn block_input() {
    // 登记 Input 后，下一次设置时钟就会把串口轮询也算进去。
    block(Wait::Input);
}

impl Scheduler {
    /// 清除阻塞任务的等待标志，并把它的槽号 `slot` 追加到队尾。调用者须确保该槽确实在等待，以免重复入队。
    fn wake_slot(&mut self, slot: usize) {
        let task = self.task(slot);
        // 先移除等待原因，后续同一通知就不会再匹配。
        task.wait = Wait::None;
        task.state = TaskState::Runnable;
        self.ready.push_back(slot);
    }

    /// 按任务号 `id` 和等待原因 `reason` 一起查找。只有找到并重新入队时返回真。
    /// 再次收到同一通知时，原来的等待原因已经清空。
    fn wake_waiter(&mut self, id: u64, reason: Wait) -> bool {
        // 队列保存的是下标。先按不可复用的任务号核对身份，再取当前槽号。
        let slot = self
            .slots
            .iter()
            .position(|s| s.as_ref().is_some_and(|t| t.id == id && t.wait == reason));
        if let Some(slot) = slot {
            self.wake_slot(slot);
        }
        slot.is_some()
    }
}

/// 尝试唤醒任务 `id`。仅当它还在等消息且此次成功入队时为真，不抢占正在运行的任务。
pub fn wake(id: u64) -> bool {
    // 只匹配队列等待，来自消息模块的通知不会打断同一任务后来的定时睡眠。
    SCHEDULER.with(|state| state.wake_waiter(id, Wait::Queue))
}

/// 返回是否还有任务在等待标准输入。无人等待时可停止串口轮询。
pub fn has_input_waiters() -> bool {
    SCHEDULER.with(|state| {
        state
            .slots
            .iter()
            // 计时睡眠和等待消息无需轮询串口。
            .any(|s| s.as_ref().is_some_and(|t| t.wait == Wait::Input))
    })
}

/// 按任务号 `id` 叫醒仍在等标准输入的读者，成功入队时为真。前台更换时也用它唤醒旧读者。
pub fn wake_input(id: u64) -> bool {
    // 这里只恢复读者的就绪状态，真正取走输入字节的是恢复后的读操作。
    SCHEDULER.with(|state| state.wake_waiter(id, Wait::Input))
}

/// 以本次中断采样的绝对拍数 `now` 为准，唤醒所有已到期的任务并返回个数。
/// 先唤醒等得最久的，同一时刻到期就按任务号从小到大。
pub fn wake_due(now: u64) -> usize {
    SCHEDULER.with(|state| {
        let mut count = 0;
        loop {
            // 每一轮挑出一个已到期的槽。唤醒会清除等待标志，下一轮自然略过它。
            let next = state
                .slots
                .iter()
                .enumerate()
                .filter_map(|(s, v)| {
                    let task = v.as_ref()?;
                    let Wait::Timer(deadline) = task.wait else {
                        return None;
                    };
                    // 三个量依次为槽号、已超过期限的拍数、任务号。
                    crate::time::reached(now, deadline).then_some((
                        s,
                        now.wrapping_sub(deadline),
                        task.id,
                    ))
                })
                // 求最大值时任务号要反过来比，才能在等待同样久时选中较小的号。
                .max_by(|a, b| a.1.cmp(&b.1).then_with(|| b.2.cmp(&a.2)));
            let Some((slot, _, _)) = next else {
                break;
            };
            state.wake_slot(slot);
            count += 1;
        }
        count
    })
}

/// 根据当前绝对拍数 `now` 选出等待时间最短的一项，返回其原始绝对截止拍数。
/// 已到期按还需等 0 拍比较，没有计时睡眠则返回 `None`。
pub fn next_sleep_deadline(now: u64) -> Option<u64> {
    SCHEDULER.with(|state| {
        state
            .slots
            .iter()
            .filter_map(|s| {
                let Wait::Timer(deadline) = s.as_ref()?.wait else {
                    return None;
                };
                Some(deadline)
            })
            // 先识别已经到期的任务，避免把负的剩余时长误读为很大的无符号数。
            .min_by_key(|deadline| {
                if crate::time::reached(now, *deadline) {
                    0
                } else {
                    deadline.wrapping_sub(now)
                }
            })
    })
}

/// 结束当前任务，`status` 是系统调用从 a0 取出的低八位退出码，原因为 1。完成通知也使用这个状态。不再返回用户程序。
pub fn exit_current_with_status(status: i32) -> ! {
    // 两个 status 分别留给 join 和消息队列。正常退出时两边收到相同的低八位。
    exit(status, status, oslab_abi::MQ_COMPLETION_REASON_NORMAL_EXIT)
}

/// 当前任务因同步异常终止，`status` 为 128 加异常码低八位，`join` 看到原因 2。完成通知另用 -1 作状态。不再返回。
pub fn exit_current_with_task_trap(status: i32) -> ! {
    // join 仍能看到按异常码计算的状态，完成消息则按约定统一写入 -1。
    exit(status, -1, oslab_abi::MQ_COMPLETION_REASON_TASK_TRAP)
}

/// 将 `status` 留给 `join`，`reason` 区分正常退出和任务异常。
/// 按预约投递完成通知时使用 `completion_status`，保证通知和等待接口各自的异常约定。
/// 永久交出处理器。此处还在任务栈上，回收工作留给换栈后的调用者。
fn exit(status: i32, completion_status: i32, reason: u32) -> ! {
    let id = current_id().unwrap();
    SCHEDULER.with(|state| {
        let slot = state.current.unwrap();
        let task = state.task(slot);
        // 先标出终态。其他模块在清理任务资源时再查询它，应该已经看到 Exited。
        task.terminal = Some((
            status,
            if reason == oslab_abi::MQ_COMPLETION_REASON_NORMAL_EXIT {
                1
            } else {
                2
            },
        ));
        task.state = TaskState::Exited;
        task.wait = Wait::None;
    });
    // 交还前台时可能要唤醒另一个任务，回调之前必须把调度表还回去。
    crate::stdio::on_task_exit(id);
    // 先处理前台归属，再让父任务收到通知。最后清理退出者自己的队列。
    crate::mq::complete_task(id, completion_status, reason);
    crate::mq::on_task_exit(id);
    switch_current();
    unreachable!("退出任务不能再被调度")
}

/// 首次从新任务预设的 `ra` 进入。把内核栈顶交给 `sscratch`，汇编使用入口和用户栈完成 `sret`，不返回。
extern "C" fn task_entry() -> ! {
    let (pc, sp, argc) = with_current_program(|p| (p.entry, p.initial_sp, p.argc));
    // 读取当前内核栈指针，下一次用户陷入从这里建帧。用户 sp 来自 ELF 装载结果。
    let kernel_sp: usize;
    unsafe { asm!("mv {}, sp", out(reg) kernel_sp, options(nostack)) };
    unsafe { oslab_task_enter(pc, sp, kernel_sp, argc) }
}
