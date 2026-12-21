//! 提交一帧像素。返回以后，用户程序可以立即在原地址准备下一帧。

use crate::{
    abi,
    user_copy::{self, Direction},
};
use oslab_virtio_gpu::Error as GpuError;

/// 提交格式编号 1。每个像素依次存蓝、绿、红、透明度四个八位分量，行间无填充。
const BGRA8888: usize = 1;

/// 启动显示会话。成功后打印设备号，帧缓冲由驱动持有到会话关闭。
/// 启动失败会中止当前内核启动流程，避免继续提交给一个无效设备。
pub fn init() {
    // 只有建立会话后才打印就绪消息。否则上层会以为显卡已经可用。
    assert_eq!(
        crate::gpu_session::oslab_display_start(),
        0,
        "启动显示设备失败"
    );
    crate::uart_write(
        "OSLAB_DISPLAY_GPU_READY device_id=16 transport_version=2 task_root_slot=258\n",
    );
}

/// 将驱动的 `error` 归为内存不足、尺寸非法或设备错误。
/// 此处使用正错误号，系统调用出口写入 a0 时再取负。
fn gpu_errno(error: GpuError) -> i64 {
    // 调用者可以缩小图像或改正参数。其余命令、队列和复位错误统一报告设备异常。
    match error {
        GpuError::OutOfMemory => abi::ENOMEM,
        GpuError::InvalidGeometry => abi::EINVAL,
        _ => abi::EIO,
    }
}

/// 提交用户的一帧图像。`args` 从 a0 到 a4 依次为地址、字节数、宽、高和格式。
/// 宽 1 至 1280 像素，高 1 至 720 像素，长度必须正好是宽乘高再乘 4。
/// 提交成功返回 `Ok(0)`。格式、原始尺寸、用户内存或驱动操作出错时返回正错误号。
pub fn dispatch(args: [usize; 5]) -> Result<usize, i64> {
    let [pointer, length, width, height, format] = args;
    // 先按寄存器的原始宽度检查。限制了宽高以后，乘积最大是 3 686 400。
    if format != BGRA8888 || width == 0 || height == 0 || width > 1280 || height > 720 {
        return Err(abi::EINVAL);
    }
    if length != width * height * 4 {
        return Err(abi::EINVAL);
    }

    crate::task::with_current_space(|space| {
        // 先确认每一页都可读，避免在调整驱动缓冲区之后才发现跨页错误。
        user_copy::validate(space, pointer, length, Direction::ReadFromUser)
            .map_err(user_copy::Error::errno)?;

        // 提交 1 × 1 时，target 恰好有四个字节。设备要求的最小尺寸由驱动另行处理。
        crate::gpu_session::with_display(|gpu| {
            let target = gpu
                .prepare_frame(width as u32, height as u32)
                .map_err(gpu_errno)?;
            user_copy::copy_in(space, pointer, target).map_err(user_copy::Error::errno)?;
            // 整个副本写完才提交。驱动无需借用用户地址，返回后应用可立即改原数组。
            gpu.present_frame().map_err(gpu_errno)?;
            Ok(0)
        })
    })
}
