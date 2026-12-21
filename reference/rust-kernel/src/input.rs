//! 将完整的键盘更新交给用户。先检查缓冲区并复制，最后才从队列中移除。
use crate::{
    abi,
    graphics_hal::KernelHal,
    runtime::KernelCell,
    user_copy::{self, Direction},
};
use core::ptr::NonNull;
use oslab_virtio_input::{EventRecord, InputAdapter, KEYBOARD_SOURCE, MAX_READ_RECORDS};
use virtio_drivers::{
    device::input::VirtIOInput,
    transport::mmio::{MmioTransport, VirtIOHeader},
};

/// 把输入队列、DMA 回调和寄存器窗口组合为本内核的键盘驱动。窗口在本次启动中始终映射。
type Keyboard = InputAdapter<KernelHal, MmioTransport<'static>>;
/// 初始化前为 `None`，找到支持 A 键的设备后保存驱动和它尚未交付的记录。
static INPUT: KernelCell<Option<Keyboard>> = KernelCell::new(None);

/// 在单核启动阶段接入第一个可用键盘，已经接入时直接返回。
/// 键盘和指针设备都报告 18，适配器还会检查 A 键能力。
/// 寄存器无效、无法建立队列或最终找不到合适的设备时进入 panic 处理，串口保留标记和可取得的源码位置。
pub fn init() {
    if INPUT.with(|input| input.is_some()) {
        return;
    }
    for address in crate::devices::matching(18) {
        let header = NonNull::new(address as *mut VirtIOHeader).unwrap();
        // devices::discover 已经永久映射这一页，当前还没有其他使用者。
        let transport = unsafe { MmioTransport::new(header, 4096) }.expect("输入设备窗口");
        let device = VirtIOInput::<KernelHal, _>::new(transport).expect("无法启动输入队列");
        // 只有通过能力检查的设备才留在 INPUT 中。跳过指针设备，继续找键盘。
        if let Ok(keyboard) = InputAdapter::attach(device, KEYBOARD_SOURCE) {
            INPUT.with(|input| *input = Some(keyboard));
            crate::uart_write(
                "OSLAB_VIRTIO_INPUT_READY device_id=18 transport_version=2 source=keyboard queue=64\n",
            );
            return;
        }
    }
    panic!("没有找到支持 A 键的输入设备");
}

/// 处理 1034 号调用。`args` 依次为用户目标地址、容量（1 至 16 条）和保留标志 0。
/// 成功返回完整记录数，每条 16 字节。没有可交付的更新时返回 0，不访问目标地址。
/// 错误分支带正错误号，系统调用出口再取负。复制失败时不消费队首。
pub(crate) fn dispatch(args: [usize; 3]) -> Result<usize, i64> {
    let [address, capacity, flags] = args;
    // 先检查记录数换算成字节数会不会溢出，再判断容量是否在允许范围内。
    let length = capacity.checked_mul(16).ok_or(abi::EOVERFLOW)?;
    if !(1..=MAX_READ_RECORDS).contains(&capacity) || flags != 0 {
        return Err(abi::EINVAL);
    }

    // 借用 INPUT 期间不阻塞、不调度。退出闭包并写好 a0 后，分派函数才在返回用户态前让出处理器。
    INPUT.with(|slot| {
        let keyboard = slot.as_mut().ok_or(abi::ENODEV)?;
        keyboard.ack_interrupt();
        keyboard.poll();
        // 先在内核中试取，不删除队首。容量不够时不能拆散同一组按键更新。
        let mut records = [EventRecord::default(); MAX_READ_RECORDS];
        let n = keyboard
            .peek(&mut records[..capacity])
            .map_err(|_| abi::ENODEV)?;
        if n == 0 {
            return Ok(0);
        }

        crate::task::with_current_space(|space| {
            // 容量为 3，只有两条能交付。检查 48 字节，写入 32 字节。
            user_copy::validate(space, address, length, Direction::WriteToUser)
                .map_err(user_copy::Error::errno)?;
            let mut bytes = [[0u8; 16]; MAX_READ_RECORDS];
            for (record, slot) in records[..n].iter().zip(&mut bytes) {
                record.encode_le(slot);
            }
            user_copy::copy_out(space, address, bytes[..n].as_flattened())
                .map_err(user_copy::Error::errno)
        })?;
        // 用户已读得到这批记录，至此才允许队首向前移动。
        keyboard.commit(n).map_err(|_| abi::ENODEV)?;
        Ok(n)
    })
}
