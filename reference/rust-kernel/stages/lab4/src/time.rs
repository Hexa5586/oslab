//! 固件接收的是 time 计数器的目标值。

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
