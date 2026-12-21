//! 这里只有一个任务。用两份内核现场就能看清 yield 在哪里停下，又从哪里接着走。

use crate::{elf_loader::LoadedProgram, runtime::KernelCell, sv39::Space};
use core::arch::{asm, global_asm};

global_asm!(include_str!("task_switch.S"));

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

/// 独立的内核栈。内部字节数组以 16 字节对齐，使用高地址一端作为初始栈顶。
#[repr(align(16))]
struct Stack([u8; STACK_SIZE]);

/// 任务内核栈放在静态区。即使临时借用结束，汇编保存的栈地址也始终有效。
static mut STACK: Stack = Stack([0; STACK_SIZE]);

/// 返回唯一的任务内核栈起始地址，向上加 `STACK_SIZE` 才是栈顶。
/// 用裸指针取地址，避免为仍有活动帧的整张栈创建可变引用。
fn stack_base() -> *mut u8 {
    // 元组字段 .0 是栈的字节数组。cast 取同一地址的字节指针，便于按字节加偏移。
    unsafe { (&raw mut STACK.0).cast() }
}

/// 创建、运行或等待任务时可能遇到的错误。`kernel_api` 将其转换为 S 态接口的负错误码。
#[derive(Clone, Copy, Debug)]
pub enum Error {
    /// 没有空槽。尚未被回收的退出任务仍占着位置。
    Full,
    /// 下一个编号超出有符号 64 位正整数范围，避免和错误码混淆。
    IdExhausted,
    /// 试图嵌套运行，可能覆盖调用者仍在使用的现场。
    AlreadyRunning,
    /// 找不到这个任务号，可能未创建，也可能已经回收。
    NotJoinable,
    /// 开始运行时没有可执行的任务。
    NoRunnable,
}

/// 一次成功创建所拥有的程序和执行状态。任务交出处理器后，记录仍保留到最终回收。
struct Task {
    /// 本次启动内从 1 开始分配的身份编号，复用槽时会换新号。
    id: u64,
    /// 任务拥有的私有地址空间和初次进入 U 态时所需的寄存器值。
    program: LoadedProgram,
    /// 当前是否正在执行这个用户程序或它触发的内核调用。
    running: bool,
    /// 退出时保存给 `join` 的状态和原因。正常退出原因为 1，用户异常为 2，运行中为 `None`。
    terminal: Option<(i32, u32)>,
    /// 下一次调入时恢复的内核现场，与任务专用的内核栈配套。
    context: KernelContext,
}

/// 唯一任务槽和随内核保留的状态。取走任务时保留下一个可分配编号。
struct Slot {
    /// 下一次创建成功要发的任务号。只递增，不随任务回收而回退。
    next_id: u64,
    /// `None` 表示可创建。即使任务已经退出，回收前这里仍为 `Some`。
    task: Option<Task>,
    /// `run_once` 调用者的现场。任务让出或退出时从这里恢复。
    caller: KernelContext,
}

/// 单核的任务存储。只在 `with` 闭包内借用，进入用户态前必须归还，系统调用还会用到它。
static SLOT: KernelCell<Slot> = KernelCell::new(Slot {
    next_id: 1,
    task: None,
    caller: KernelContext::EMPTY,
});

/// 检查空槽，返回可用的候选任务号。没有空槽报 `Full`，编号用尽报 `IdExhausted`。
/// 空槽可以复用，任务号只发一次。直到创建成功才递增计数，装载失败不会浪费编号。
pub fn available_id() -> Result<u64, Error> {
    SLOT.with(|slot| {
        if slot.task.is_some() {
            return Err(Error::Full);
        }
        // 任务号将作为有符号返回值使用，高位不能占用。
        if slot.next_id > i64::MAX as u64 {
            return Err(Error::IdExhausted);
        }
        Ok(slot.next_id)
    })
}

/// 接管已装载的 `program`，成功返回非零任务号。退出后保留结果，等待 `join` 取走。
/// 槽满或编号用尽时释放程序资源并返回相应错误。
pub fn create_joinable(program: LoadedProgram) -> Result<u64, Error> {
    let id = match available_id() {
        Ok(id) => id,
        Err(e) => {
            // 所有权还没交给任务槽，须由创建者收回程序页和页表。
            program.release().expect("回收未能启动的程序");
            return Err(e);
        }
    };
    SLOT.with(|slot| {
        // 确认可以创建之后才占用槽。成功记录任务后再消耗这个编号。
        slot.task = Some(Task {
            id,
            program,
            running: false,
            terminal: None,
            context: KernelContext::entry(task_entry, stack_base() as usize + STACK_SIZE),
        });
        slot.next_id += 1;
    });
    Ok(id)
}

/// 按任务号 `id` 借出 S 态地址空间句柄。查无此号时返回 `None`。
/// 可以在退出后、回收前检查程序最后写的内容。借用者不能销毁空间，任务回收后句柄立即失效。
pub fn address_space(id: u64) -> Option<*mut core::ffi::c_void> {
    SLOT.with(|slot| {
        let task = slot.task.as_mut().filter(|t| t.id == id)?;
        // 取 Box 所指对象的地址。外层任务记录仍持有它，裸指针不会延长生命周期。
        Some((&raw mut *task.program.space).cast())
    })
}

/// 让 `action` 短暂访问当前程序，例如调整 `brk`，返回闭包的结果。
/// 必须有正在运行的任务。借用期间不能换栈或再次借用任务表。
pub(crate) fn with_current_program<T>(action: impl FnOnce(&mut LoadedProgram) -> T) -> T {
    SLOT.with(|slot| {
        let task = slot.task.as_mut().expect("用户程序已经装好");
        assert!(task.running);
        // 闭包结束后归还可变借用，任务仍持有自己的程序。
        action(&mut task.program)
    })
}

/// 让 `action` 只读访问当前任务的地址空间，返回闭包的结果。
/// 只能在任务运行中调用，闭包完成前不得换栈或再次借用任务表。
pub fn with_current_space<T>(action: impl FnOnce(&Space) -> T) -> T {
    // 仅把空间的共享引用交给回调，闭包返回时一并结束外层的程序借用。
    with_current_program(|program| action(&program.space))
}

/// 运行唯一的任务直至下次 `yield` 或退出，返回 `Ok(())`。首次从 `task_entry` 开始，
/// 以后接在 `return_to_caller` 换栈处。无可运行任务报 `NoRunnable`，重入报 `AlreadyRunning`。
pub fn run_once() -> Result<(), Error> {
    let (caller, next) = SLOT.with(|slot| {
        let task = slot.task.as_mut().ok_or(Error::NoRunnable)?;
        if task.running {
            return Err(Error::AlreadyRunning);
        }
        if task.terminal.is_some() {
            return Err(Error::NoRunnable);
        }
        // 先标记为运行中，以便系统调用能找到本任务的地址空间。
        task.running = true;
        unsafe { task.program.space.activate() };
        Ok((&raw mut slot.caller, &raw const task.context))
    })?;
    // 两个地址在静态区，互不重叠。换栈前已经归还了 SLOT 的借用。
    unsafe { oslab_task_switch(caller, next) };
    Ok(())
}

/// 反复运行到任务结束，取得终态后返回 `Ok(())`。若没有待运行任务或已经在运行，返回 `run_once` 的错误。
pub fn run() -> Result<(), Error> {
    loop {
        // yield 只结束一轮。只有已保存退出结果时，才能离开循环。
        run_once()?;
        if SLOT.with(|slot| slot.task.as_ref().unwrap().terminal.is_some()) {
            return Ok(());
        }
    }
}

/// 从任务内核栈回到 `run_once` 的调用者。启动栈和任务内核栈都在高半区，换回启动页表后仍可访问。
fn return_to_caller() {
    let (old, caller) = SLOT.with(|slot| {
        let task = slot.task.as_mut().unwrap();
        task.running = false;
        (&raw mut task.context, &raw const slot.caller)
    });
    unsafe { crate::sv39::activate_boot() };
    // 与 run_once 里的切换方向相反。等下一次调用 run_once 时，这里才返回。
    unsafe { oslab_task_switch(old, caller) };
}

/// 主动交还处理器，下一次 `run_once` 恢复同一内核栈后，此调用才返回。
pub fn yield_current() {
    // 保留任务的内核现场，不写退出结果，下一轮仍可从这次调用后继续。
    return_to_caller();
}

/// 结束当前任务，`status` 是系统调用从 a0 取出的低八位退出码，原因为 1。不再返回用户程序。
pub fn exit_current_with_status(status: i32) -> ! {
    // 1 标记主动退出，允许 join 把 status 当作用户提供的退出码。
    exit(status, 1)
}

/// 当前任务因同步异常终止，`status` 为 128 加异常码低八位，`join` 看到原因 2。不再返回。
pub fn exit_current_with_task_trap(status: i32) -> ! {
    // 2 标记异常结束，即使 status 恰好落在正常退出码的范围内仍可区分。
    exit(status, 2)
}

/// 将 `status` 留给 `join`，`reason` 区分正常退出和任务异常。
/// 永久交出处理器。此处还在任务栈上，回收工作留给换栈后的调用者。
fn exit(status: i32, reason: u32) -> ! {
    SLOT.with(|slot| {
        // 先留下结果。返回调用者之后，run_once 会拒绝再次调度有终态的任务。
        slot.task.as_mut().unwrap().terminal = Some((status, reason));
    });
    return_to_caller();
    unreachable!("退出的任务不能再次运行")
}

/// 首次从新任务预设的 `ra` 进入。把内核栈顶交给 `sscratch`，汇编使用入口和用户栈完成 `sret`，不返回。
extern "C" fn task_entry() -> ! {
    let (pc, sp) = with_current_program(|p| (p.entry, p.initial_sp));
    // 读取内核栈指针供下一次陷入建帧。用户 sp 来自装载结果，无参任务的 argc 固定为 0。
    let kernel_sp: usize;
    unsafe { asm!("mv {}, sp", out(reg) kernel_sp, options(nostack)) };
    unsafe { oslab_task_enter(pc, sp, kernel_sp, 0) }
}

/// 等待任务 `id` 并回收它，成功返回状态和原因。可以在创建后直接等待，会先运行尚未退出的程序。
/// 未知或已回收的编号报 `NotJoinable`，无法继续运行时将调度错误交给调用者。
pub fn join(id: u64) -> Result<(i32, u32), Error> {
    // 先核对编号，防止用已回收任务的旧号意外启动新程序。
    let finished = SLOT.with(|slot| {
        let task = slot
            .task
            .as_ref()
            .filter(|t| t.id == id)
            .ok_or(Error::NotJoinable)?;
        Ok(task.terminal.is_some())
    })?;
    if !finished {
        run()?;
    }
    // 取走整个任务，留下空槽和递增后的编号。此时已经切回内核页表。
    let task = SLOT.with(|slot| slot.task.take().unwrap());
    task.program.release().expect("换回内核页表后回收用户空间");
    // 已经回到调用者的栈，现在可以清掉旧的内核栈。
    unsafe { stack_base().write_bytes(0, STACK_SIZE) };
    Ok(task.terminal.unwrap())
}

/// 把用户地址 `address` 起的 `count` 字节写到标准输出或标准错误，`fd` 分别为 1 或 2。
/// 成功返回字节数。描述符无效返回 `EBADF`，读取用户内存失败返回对应正错误号。
pub fn write(fd: usize, address: usize, count: usize) -> Result<usize, i64> {
    if fd != 1 && fd != 2 {
        return Err(crate::abi::EBADF);
    }
    with_current_space(|space| {
        // 先核对完整源区间。后一页无效时，前一页的内容也不能先发出去。
        crate::user_copy::validate(
            space,
            address,
            count,
            crate::user_copy::Direction::ReadFromUser,
        )
        .map_err(crate::user_copy::Error::errno)?;
        // 用固定容量的内核数组分批中转，最后一批可能不足 128 字节。
        let mut buffer = [0u8; 128];
        let mut done = 0;
        while done < count {
            let n = (count - done).min(buffer.len());
            crate::user_copy::copy_in(space, address + done, &mut buffer[..n])
                .map_err(crate::user_copy::Error::errno)?;
            crate::uart::write(&buffer[..n]);
            done += n;
        }
        Ok(count)
    })
}
