//! 从链接脚本找到本次开机的可写 MiniFS 镜像。shell 自己也在这份镜像里。

use crate::{diagnostic, elf_loader, minifs_user, sleep, stdio, task, time, uart_write};

unsafe extern "C" {
    /// 链接脚本标出的内存盘第一个字节。取符号地址就是传给挂载函数的缓冲区起点。
    static __ramdisk_start: u8;
    /// 有效镜像结束后的第一个地址，不包括链接脚本为整块内存盘预留的余量。
    static __ramdisk_used_end: u8;
}

/// 用例卸载各自的镜像后，挂上供交互程序共用的课程镜像。
/// 起止地址颠倒或挂载失败会停止启动，否则后续程序都在这块内存上读写。
pub fn mount_course() {
    let start = &raw const __ramdisk_start as usize;
    let end = &raw const __ramdisk_used_end as usize;
    let length = end.checked_sub(start).expect("镜像末端应在起点之后");
    // 链接脚本给镜像留出可写内存，挂载期间由文件系统独占。
    let rc = unsafe { minifs_user::oslab_minifs_mount(start as *mut u8, length as u64) };
    assert_eq!(rc, 0, "挂载课程镜像失败");
}

/// 从当前根取出 `shell` 并把串口输入交给它。这个首任务由内核启动，后续命令才走 `spawn`。
/// 运行到任务退出，回收后请求关机。镜像、任务槽或定时器等启动条件不满足时报告错误并停止。
pub fn run_shell() -> ! {
    // 只在闭包里借用文件字节。装载器将各段放进新地址空间，运行程序时不再持有文件借用。
    let id = minifs_user::with_root(|fs| {
        let elf = fs
            .lookup(b"shell")
            .expect("文件名应当合法")
            .expect("课程镜像里缺少 shell");
        task::available_id().expect("没有空闲任务槽或任务号");
        let program = elf_loader::load(elf, &[b"shell"]).expect("装载 shell 失败");
        Ok(task::create_joinable(program).expect("创建 shell 任务失败"))
    })
    .expect("还没有挂载课程镜像");

    // 在调度前登记输入所有者，shell 第一次读命令时才有权限取字符。
    stdio::set_stdin_owner(id).expect("无法把标准输入交给 shell");
    sleep::start_production_preemption();
    uart_write("OSLAB_INITIAL_TASK_READY\n");
    task::run().expect("运行 shell 失败");
    // 调度已经结束，先停止时钟打断，再回收首任务并读取它的退出状态。
    time::disable_interrupts();
    time::set_absolute(u64::MAX).expect("停止定时器失败");
    let (status, _) = task::join(id).expect("回收 shell 失败");
    uart_write("OSLAB_REFERENCE_EXIT status=");
    diagnostic::decimal(status.unsigned_abs() as usize);
    uart_write("\n");
    crate::shutdown()
}
