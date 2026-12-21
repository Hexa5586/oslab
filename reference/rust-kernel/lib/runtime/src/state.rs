//! 在一次短调用里借用内核的全局状态。适合页的归属表、就绪队列等小范围操作。

use core::{
    cell::UnsafeCell,
    sync::atomic::{AtomicBool, Ordering},
};

/// `with` 接受一个闭包，闭包可以修改里面的值。调用结束后，下一处代码才能借用。
///
/// `KernelCell` 不关闭中断，也不等正在借用的人归还。要是中断处理程序也会访问同一个对象，
/// 先关中断，或者用 `try_with` 并处理借用失败。睡眠、让出处理器、换栈之前先结束借用。
///
/// `R` 与借用的生命周期无关，不能把指向内部的引用作为返回值带走。
///
/// ```
/// use oslab_runtime::KernelCell;
/// static NEXT: KernelCell<usize> = KernelCell::new(0);
/// let index = NEXT.with(|next| {
///     let i = *next;
///     *next = (i + 1) % 4;
///     i
/// });
/// assert_eq!(index, 0);
/// ```
pub struct KernelCell<T> {
    /// 仅当值为 false 时允许取得新借用。成功者把它置为 true，在离开时清回 false。
    busy: AtomicBool,
    /// 实际保存的状态。`UnsafeCell` 允许通过共享引用取得内部裸指针，互斥访问由 busy 保证。
    value: UnsafeCell<T>,
}

/// 允许多个执行流持有同一个容器的共享引用。
///
/// # Safety
/// 只有取得 busy 标志的执行流可以借用内部数据。若前后两次借用发生在不同执行流，
/// 内部的值也必须能在它们之间转移，因此要求 `T: Send`。
unsafe impl<T: Send> Sync for KernelCell<T> {}

impl<T> KernelCell<T> {
    /// 创建一份可独占借用的内核状态。可用于静态变量的初始化。
    ///
    /// - `value`  类型为 `T` 的初值。调用时把它交给新对象保管。
    ///
    /// 返回一个尚未被借用的 `KernelCell<T>`。
    pub const fn new(value: T) -> Self {
        // value 的所有权随构造移入容器，此时还没有任何调用拿到可变引用。
        Self {
            busy: AtomicBool::new(false),
            value: UnsafeCell::new(value),
        }
    }

    /// 临时独占借用内部值，调用结束时自动归还。
    ///
    /// - `f`  在取得借用后执行一次的闭包。可以修改 `T`，返回值 `R` 不能借用内部数据。
    ///
    /// 直接返回 `f` 的结果。进入等待、让出处理器或切换栈之前要先结束借用。
    ///
    /// # Panics
    /// 同一个对象已经被借用时触发 panic。能接受失败时用 [`Self::try_with`]。
    #[track_caller]
    pub fn with<R>(&self, f: impl FnOnce(&mut T) -> R) -> R {
        // 与 try_with 共用检查和归还路径，只把借不到时的 None 转为调用处的 panic。
        self.try_with(f)
            .expect("同一份内核状态尚未归还。请在再次借用前先退出上一次 with")
    }

    /// 尝试独占借用内部值，不等待已有借用结束。
    ///
    /// - `f`  取得借用后执行一次的闭包。可以修改 `T`，返回值 `R` 不能借用内部数据。
    ///
    /// 借用成功时返回 `Some(f(...))`。同一对象已被借用时立即返回 `None`，不执行 `f`。
    pub fn try_with<R>(&self, f: impl FnOnce(&mut T) -> R) -> Option<R> {
        // 只有从 false 改成 true 的调用才能继续。Acquire 与上次归还时的 Release 配对，
        // 保证看到上一次写入。失败时不访问内部值，问号直接返回 None。
        self.busy
            .compare_exchange(false, true, Ordering::Acquire, Ordering::Relaxed)
            .ok()?;
        // 保留这个局部变量直到闭包结束。返回时自动执行 Drop，包括闭包把错误值作为结果交回的情形。
        let _loan = Loan(&self.busy);
        // SAFETY: 上一步保证独占。闭包返回的 R 不借用 value，随后 _loan 自动归还。
        Some(f(unsafe { &mut *self.value.get() }))
    }
}

/// 一次独占借用的归还凭据。唯一的字段借用所属 `KernelCell` 的 busy 标志，
/// 生命周期 `'a` 保证归还标志时对应的对象仍存在。
struct Loan<'a>(&'a AtomicBool);

impl Drop for Loan<'_> {
    /// 离开借用作用域时清除 `self` 对应的占用标记，同时发布本轮对内部状态的修改。
    fn drop(&mut self) {
        // 下一位成功取得借用者可以看到本次归还以前的写入。
        self.0.store(false, Ordering::Release);
    }
}

/// 用两个短例子检查借用范围和出错路径，测试不依赖内核设备。
#[cfg(test)]
mod tests {
    use super::KernelCell;

    /// 在 a 的闭包内再借 a 应立即失败，借 b 仍应成功。退出后再读 a 核对写入结果。
    #[test]
    fn reentering_one_cell_does_not_stop_another() {
        let a = KernelCell::new(7);
        let b = KernelCell::new(3);
        a.with(|x| {
            // 若同一个对象的闭包竟然运行，就在这里报错。另一个对象有自己独立的 busy 标志。
            assert_eq!(a.try_with(|_| panic!("重复借用")), None::<()>);
            *x += b.with(|y| *y);
        });
        assert_eq!(a.try_with(|x| *x), Some(10));
    }

    /// 验证闭包返回错误值时也会释放借用。下一次应能正常读取之前保存的字节。
    #[test]
    fn an_error_return_ends_the_loan() {
        let value = KernelCell::new([b'A', b'B']);
        // 两字节数组没有下标 2。让闭包返回 Err，再借同一个对象检查标志已经复原。
        let first = value.with(|x| x.get(2).copied().ok_or(-22));
        assert_eq!(first, Err(-22));
        assert_eq!(value.with(|x| x[0]), b'A');
    }
}
