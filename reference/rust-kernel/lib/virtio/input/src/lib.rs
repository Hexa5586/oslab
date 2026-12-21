#![no_std]
//! 已提供的 Virtio 输入封装：消费 vendor 上游驱动的事件，按 SYN_REPORT 分组成完整更新。
//! 我们仍需提供 Hal、有效 MMIO transport、轮询/中断调用点和向用户缓冲安全复制的路径。
//! EventQueue 暂存实际设备记录，不替内核实现输入系统调用或进程唤醒。

extern crate alloc;

use core::marker::PhantomData;
use virtio_drivers::{
    Hal,
    device::input::{InputConfigSelect, VirtIOInput},
    transport::Transport,
};

// evdev 类型/键码及来源标识；一次设备更新以 EV_SYN/SYN_REPORT 结束。
/// evdev 的同步事件类型编号。
pub const EV_SYN: u16 = 0;
/// EV_SYN 中结束一次完整设备更新的事件码。
pub const SYN_REPORT: u16 = 0;
/// evdev 的按键事件类型编号。
pub const EV_KEY: u16 = 1;
/// Linux 输入键码表中物理 A 键的编号。
pub const KEY_A: u16 = 30;
/// 课程 ABI 用来源零标识驱动合成的记录。
pub const SYNTHETIC_SOURCE: u16 = 0;
/// 课程 ABI 为键盘分配的来源编号。
pub const KEYBOARD_SOURCE: u16 = 1;
/// 课程 ABI 为平板指针分配的来源编号。
pub const TABLET_SOURCE: u16 = 2;
/// 课程 ABI 用 16 位全一类型与真实 evdev 类型区分，报告输入溢出。
pub const OVERFLOW_TYPE: u16 = u16::MAX;
/// 溢出类型内的标记编号，由课程输入 ABI 规定。
pub const OVERFLOW_CODE: u16 = 1;
/// 课程 ABI 标志位 0 表示这是溢出记录。
pub const OVERFLOW_FLAG: u16 = 1;
/// 课程环形队列最多保留 64 条已提交记录。
pub const QUEUE_CAPACITY: usize = 64;
/// 一个完整更新含 SYN_REPORT 最多允许 16 条记录。
pub const MAX_UPDATE_RECORDS: usize = 16;
/// 单次 ABI 读取的记录数上限，按条而非按字节计。
pub const MAX_READ_RECORDS: usize = 16;

#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
/// 内核使用的事件值。交给用户时由 `encode_le` 逐字段编码，从而让字节顺序和偏移独立于 Rust 内部布局。
pub struct EventRecord {
    /// evdev 事件类型，或溢出标记类型。
    pub event_type: u16,
    /// 类型内的事件编号，例如键码。
    pub code: u16,
    /// 设备上报的有符号值。对按键，1 和 0 分别表示按下和释放。溢出标记中表示丢弃的记录数。
    pub value: i32,
    /// 键盘/指针等来源，合成溢出事件使用 SYNTHETIC_SOURCE。
    pub source: u16,
    /// 普通记录为零，溢出标记带 OVERFLOW_FLAG。
    pub flags: u16,
    /// 记录序号，按 u32 回绕，包含丢弃期间的推进。
    pub sequence: u32,
}

impl EventRecord {
    /// 把当前事件编码为用户接口规定的小端记录。
    ///
    /// - `out`（写出）  恰好 16 字节。依次写入类型、编号、值、来源、标志和序号，覆盖整个数组。
    pub fn encode_le(self, out: &mut [u8; 16]) {
        // 前三个字段沿用设备的 8 字节布局，后 8 字节是内核补充的来源、标志和序号。
        out[0..2].copy_from_slice(&self.event_type.to_le_bytes());
        out[2..4].copy_from_slice(&self.code.to_le_bytes());
        out[4..8].copy_from_slice(&self.value.to_le_bytes());
        out[8..10].copy_from_slice(&self.source.to_le_bytes());
        out[10..12].copy_from_slice(&self.flags.to_le_bytes());
        out[12..16].copy_from_slice(&self.sequence.to_le_bytes());
    }
}

/// 表示设备能力、调用者缓冲容量或消费边界不满足约定。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum InputError {
    /// 设备能力查询失败或不支持所需键码。
    UnsupportedKeyboard,
    /// 读取缓冲区长度不在 1 到 16 条之间。它以记录计数，每条编码后占 16 字节。
    InvalidCapacity,
    /// 消费数量超出快照或切断一次完整更新。
    InvalidCommit,
}

/// 固定容量的事件队列。只有收到 SYN_REPORT 才公开一组更新，读取方不会看到半组事件。
/// 单次更新过长或队列空间不足时，撤下旧记录并以一条合成标记报告损失，随后继续接收。
pub struct EventQueue {
    /// 只保存已提交的完整更新与合成溢出标记的环形存储。
    records: [EventRecord; QUEUE_CAPACITY],
    /// 下一个尚未交付的记录在环中的位置。
    head: usize,
    /// 已提交、尚未消费的有效条数。
    len: usize,
    /// 下一条事件使用的序号，达到上界后按 32 位回绕。
    sequence: u32,
    /// 尚未收到终止标记的更新暂存在这里。
    update: [EventRecord; MAX_UPDATE_RECORDS],
    /// 暂存区中的有效记录数，包含已收到的同步记录。
    update_len: usize,
    /// 当前更新过长，需丢弃到下一个 SYN_REPORT 为止。
    dropping_update: bool,
    /// 溢出标记要报告的丢弃数量，以 i32 上界饱和。
    dropped_in_update: i32,
}

impl EventQueue {
    /// 创建并返回空队列。暂存区和可读区都内嵌在对象中，适用于静态初始化，无需堆分配。
    pub const fn new() -> Self {
        // 两个数组的空位都先填零。是否存在有效记录只看各自的长度，不能用零值判断，同步记录也可能全为零。
        Self {
            records: [EventRecord {
                event_type: 0,
                code: 0,
                value: 0,
                source: 0,
                flags: 0,
                sequence: 0,
            }; QUEUE_CAPACITY],
            head: 0,
            len: 0,
            sequence: 0,
            // 将尚未结束的一组放在单独的暂存区。后续 poll 可以接着填，peek 仍只能读取已完成的组。
            update: [EventRecord {
                event_type: 0,
                code: 0,
                value: 0,
                source: 0,
                flags: 0,
                sequence: 0,
            }; MAX_UPDATE_RECORDS],
            update_len: 0,
            dropping_update: false,
            dropped_in_update: 0,
        }
    }

    /// 按原顺序接收一条真实设备事件，收到 SYN_REPORT 时发布整组更新。
    ///
    /// - `event_type`  设备事件类型，如 1 表示按键，0 表示同步。
    /// - `code`  该类型内的 16 位编号，A 键编号为 30。类型和编号都为 0 表示本组结束。
    /// - `value`  设备报告的 32 位有符号值，具体含义由类型和编号决定。
    /// - `source`  键盘用 1，指针设备用 2。0 留给合成记录，此方法只记录传入的来源值。
    ///
    /// 一组含结束记录最多 16 条。超长时丢弃到本组末尾，用溢出记录报告损失。
    pub fn push_source(&mut self, event_type: u16, code: u16, value: i32, source: u16) {
        // record 保存设备原始类型、码和值，再附加来源与全局序号。
        let record = EventRecord {
            event_type,
            code,
            value,
            source,
            flags: 0,
            sequence: self.sequence,
        };
        self.sequence = self.sequence.wrapping_add(1);
        // 丢弃过程中仍推进 sequence 和丢弃计数，遇终止标记才恢复。
        if self.dropping_update {
            self.dropped_in_update = self.dropped_in_update.saturating_add(1);
            if event_type == EV_SYN && code == SYN_REPORT {
                self.finish_overflow();
            }
            return;
        }
        // 暂存已满又来一条，此时需报告旧可见记录和这整组的损失。
        if self.update_len == MAX_UPDATE_RECORDS {
            self.dropping_update = true;
            self.dropped_in_update = self
                .len
                .saturating_add(self.update_len + 1)
                .min(i32::MAX as usize) as i32;
            // 计入丢弃总数后立即撤下旧记录。等 SYN 时也不能再被读走。
            self.head = 0;
            self.len = 0;
            self.update_len = 0;
            // 本条若恰好是同步标记，可立即结束丢弃，无须再等一组。
            if event_type == EV_SYN && code == SYN_REPORT {
                self.finish_overflow();
            }
            return;
        }
        self.update[self.update_len] = record;
        self.update_len += 1;
        // 收到 SYN_REPORT 才能把暂存记录发布为完整更新。
        if event_type == EV_SYN && code == SYN_REPORT {
            self.commit_update();
        }
    }

    /// 在收齐 SYN_REPORT 后，将暂存的更新一次性放到队尾。若剩余位置不够，旧记录和新组都计入损失。
    fn commit_update(&mut self) {
        // 剩余容量不够整组时，用一条溢出通知代替排队中的旧记录和新组。
        if self.len + self.update_len > QUEUE_CAPACITY {
            self.dropped_in_update = self
                .len
                .saturating_add(self.update_len)
                .min(i32::MAX as usize) as i32;
            self.len = 0;
            self.head = 0;
            self.update_len = 0;
            self.finish_overflow();
            return;
        }
        // index 顺序走过暂存区，保持设备的事件次序。
        for index in 0..self.update_len {
            self.append(self.update[index]);
        }
        self.update_len = 0;
    }

    /// 在被丢弃的更新结束时生成一条合成溢出记录。清空丢弃状态，允许下一组从头接收。
    fn finish_overflow(&mut self) {
        // 旧记录和无法保留的更新一起作废。溢出记录独自成组，不需要在其后追加 SYN_REPORT。
        self.len = 0;
        self.head = 0;
        self.append(EventRecord {
            event_type: OVERFLOW_TYPE,
            code: OVERFLOW_CODE,
            value: self.dropped_in_update,
            source: SYNTHETIC_SOURCE,
            flags: OVERFLOW_FLAG,
            sequence: self.sequence,
        });
        // 丢弃的原始记录已经各自占用了序号，报告损失的合成记录也要再占用一个。
        self.sequence = self.sequence.wrapping_add(1);
        self.dropping_update = false;
        self.dropped_in_update = 0;
    }

    /// 把 `record` 追加到环形队尾，保留原有来源和序号。调用者先确认尚有空间。
    fn append(&mut self, record: EventRecord) {
        // 例如队首为 63 且已有一条记录，下一条要写到 0 号槽。用余数处理跨越数组末尾的情况。
        let index = (self.head + self.len) % QUEUE_CAPACITY;
        self.records[index] = record;
        self.len += 1;
    }

    /// 从队首复制完整的更新，不移除记录，不等待新事件。
    ///
    /// - `out`（写出）  可写切片，长度为 1 到 16 条记录。每条编码后 16 字节，最多 256 字节。
    ///
    /// 返回 `Ok(实际条数)`。队列为空或第一组装不下返回 `Ok(0)`。容量非法返回 [`InputError::InvalidCapacity`]。
    ///
    /// 复制给用户前先保留队列，成功后再调用 [`Self::commit`]。期间不要再次轮询、添加事件或修改队首。
    pub fn peek(&self, out: &mut [EventRecord]) -> Result<usize, InputError> {
        // 空缓冲或超出 16 条上限都无效。
        if out.is_empty() || out.len() > MAX_READ_RECORDS {
            return Err(InputError::InvalidCapacity);
        }
        // copied 是目标中已填条数，offset 是相对队首的扫描进度。
        let mut copied = 0;
        let mut offset = 0;
        while offset < self.len && copied < out.len() {
            // first 若为溢出标记，本身就是可独立交付的一条记录。
            let first = self.records[(self.head + offset) % QUEUE_CAPACITY];
            if first.event_type == OVERFLOW_TYPE {
                out[copied] = first;
                copied += 1;
                offset += 1;
                continue;
            }
            // update_len 是到同步终止符的条数，含终止符。未结束或目标放不下则留待下次。
            let update_len = self.update_len_from(offset);
            if update_len == 0 || copied + update_len > out.len() {
                break;
            }
            // index 给出当前完整更新内的位置，按环容量取模跨越物理环尾。
            for index in 0..update_len {
                out[copied + index] = self.records[(self.head + offset + index) % QUEUE_CAPACITY];
            }
            copied += update_len;
            offset += update_len;
        }
        Ok(copied)
    }

    /// 成功交付后，从同一队列移除完整更新和溢出标记。
    ///
    /// - `count`  传 [`Self::peek`] 返回并且实际交付的条数，允许为 0。两步之间不能修改队列。
    ///
    /// 成功返回 `Ok(())`。越过已有记录或拆开整组更新返回 [`InputError::InvalidCommit`]，队列不变。
    pub fn commit(&mut self, count: usize) -> Result<(), InputError> {
        // count 不能越过可见尾部，之后再验证它不会把完整更新切开。
        if count > self.len {
            return Err(InputError::InvalidCommit);
        }
        let mut offset = 0;
        while offset < count {
            // event 若是溢出标记可单条消费，其余记录要一直走到 SYN_REPORT。
            let event = self.records[(self.head + offset) % QUEUE_CAPACITY];
            if event.event_type == OVERFLOW_TYPE {
                offset += 1;
                continue;
            }
            let update_len = self.update_len_from(offset);
            if update_len == 0 || offset + update_len > count {
                return Err(InputError::InvalidCommit);
            }
            offset += update_len;
        }
        // 全部更新边界都核对完才移动队首，避免前几组已取走后才发现最后一组只有一半。
        self.consume(count);
        Ok(())
    }

    /// 直接把完整记录交给内核切片，写入后立即从队列移除。
    ///
    /// - `out`（写出）  可写切片，长度 1 到 16 条。只有写入成功的记录才可读取。
    ///
    /// 成功返回 `Ok(实际条数)`，队列为空或首组放不下返回 `Ok(0)`。容量非法返回 [`InputError::InvalidCapacity`]。
    ///
    /// 若后续写用户内存可能失败，改用 [`Self::peek`] 和 [`Self::commit`] 分两步操作。
    pub fn read(&mut self, out: &mut [EventRecord]) -> Result<usize, InputError> {
        // out 是内核可写切片，peek 已经完成交付。两次调用之间没有加入事件，可以立即提交相同的条数。
        let count = self.peek(out)?;
        self.commit(count)?;
        Ok(count)
    }

    /// 从相对队首的记录偏移 `offset` 开始查找一组普通事件，返回包含 SYN_REPORT 的长度。
    /// 未找到结束记录时返回 0，合成溢出标记由调用者另行处理。
    fn update_len_from(&self, offset: usize) -> usize {
        for index in offset..self.len {
            // event 对应相对位置 index。遇终止项时加一将它也包含在长度内。
            let event = self.records[(self.head + index) % QUEUE_CAPACITY];
            if event.event_type == EV_SYN && event.code == SYN_REPORT {
                return index - offset + 1;
            }
        }
        0
    }

    /// 移除队首 `count` 条记录，调用者已验证条数及完整组边界。传 0 时队列不变。
    fn consume(&mut self, count: usize) {
        // 只推进队首并减少可读条数，被移除的槽随后可复用，无需搬动其余记录。
        self.head = (self.head + count) % QUEUE_CAPACITY;
        self.len -= count;
    }

    /// 返回已提交但未消费的记录数，包含合成溢出记录，未收到 SYN_REPORT 的暂存组不计入。
    pub const fn pending(&self) -> usize {
        // 当前组的 update_len 可能非零，只有 len 对应可交付的完整记录。
        self.len
    }
}

impl Default for EventQueue {
    /// 默认值与 new 相同，暂存和可见队列均为空。
    fn default() -> Self {
        // 沿用开机时的空队列布局，序号也从零开始。
        Self::new()
    }
}

/// 把上游驱动与本地事件队列放在同一适配器中。`H` 提供 DMA 操作，`T` 负责与设备传输。
/// 内核须维持设备映射和 DMA 资源，使驱动在整个使用期间能访问队列。
pub struct InputAdapter<H: Hal, T: Transport> {
    /// 持有上游设备，负责从 Virtio 队列取出原始事件。
    device: VirtIOInput<H, T>,
    /// 对读取方发布完整更新的本地队列。
    queue: EventQueue,
    /// 附加在这台设备每条真实事件中的来源编号。
    source: u16,
    /// 在类型中保留 DMA HAL 的关联。
    _hal: PhantomData<H>,
}

impl<H: Hal, T: Transport> InputAdapter<H, T> {
    /// 取得已初始化的输入驱动，并检查该设备能否作为键盘使用。
    ///
    /// - `device`  驱动的所有权转入此方法，设备映射和 DMA 资源必须仍然有效。
    /// - `source`  此设备的真实事件来源标记。键盘传 [`KEYBOARD_SOURCE`]（1），0 留给合成记录。此方法会沿用传入的值。
    ///
    /// 成功返回适配器。无法查询按键或同步能力、或没有 A 键时返回 [`InputError::UnsupportedKeyboard`]。同步位图本身允许为空。
    pub fn attach(mut device: VirtIOInput<H, T>, source: u16) -> Result<Self, InputError> {
        // key_bits 是设备报告的键能力图，KEY_A 未设置时不能当作所需键盘。
        let key_bits = device
            .ev_bits(EV_KEY as u8)
            .map_err(|_| InputError::UnsupportedKeyboard)?;
        if !bit_is_set(&key_bits, KEY_A as usize) {
            return Err(InputError::UnsupportedKeyboard);
        }
        // 固定 QEMU 10.2.1 可能报告空 EV_SYN 能力位图，但仍发送 SYN_REPORT。
        // 因此不能只因 SYN 位图为空就拒绝设备。
        let _syn_bits = device
            .ev_bits(EV_SYN as u8)
            .map_err(|_| InputError::UnsupportedKeyboard)?;
        Ok(Self {
            device,
            queue: EventQueue::new(),
            source,
            _hal: PhantomData,
        })
    }

    /// 从设备取出已有事件，交给内部队列，按完整更新发布。
    ///
    /// 返回本次收取的原始事件数，0 到 32。没有输入立即返回 0。可交付条数要另看 [`Self::peek`]。
    pub fn poll(&mut self) -> usize {
        // seen 累加实际取得数。设备已无待取 event 时提前结束。
        let mut seen = 0;
        // 一轮最多处理 32 条，防止持续输入占满调用时间。若停在一组中间，下一轮沿用暂存区。
        while seen < 32 {
            let Some(event) = self.device.pop_pending_event() else {
                break;
            };
            // 把设备的 32 位值按有符号数解释，保留原始位模式，并为所有记录补上这台设备的来源。
            self.queue.push_source(
                event.event_type,
                event.code,
                event.value as i32,
                self.source,
            );
            seen += 1;
        }
        seen
    }

    /// 直接把完整记录交给内核切片，写入后立即从队列移除。
    ///
    /// - `out`（写出）  可写切片，长度 1 到 16 条。只有写入成功的记录才可读取。
    ///
    /// 成功返回 `Ok(实际条数)`，队列为空或首组放不下返回 `Ok(0)`。容量非法返回 [`InputError::InvalidCapacity`]。
    ///
    /// 若后续写用户内存可能失败，改用 [`Self::peek`] 和 [`Self::commit`] 分两步操作。
    pub fn read(&mut self, out: &mut [EventRecord]) -> Result<usize, InputError> {
        // 这里只读取本地队列。若要接收新到的事件，调用者需先 poll。
        self.queue.read(out)
    }

    /// 从队首复制完整的更新，不移除记录，不等待新事件。
    ///
    /// - `out`（写出）  可写切片，长度为 1 到 16 条记录。每条编码后 16 字节，最多 256 字节。
    ///
    /// 返回 `Ok(实际条数)`。队列为空或第一组装不下返回 `Ok(0)`。容量非法返回 [`InputError::InvalidCapacity`]。
    ///
    /// 复制给用户前先保留队列，成功后再调用 [`Self::commit`]。期间不要再次轮询、添加事件或修改队首。
    pub fn peek(&mut self, out: &mut [EventRecord]) -> Result<usize, InputError> {
        // 保留队首，让上层先尝试复制给用户。若复制失败，仍能再次预览同一批记录。
        self.queue.peek(out)
    }

    /// 成功交付后，从同一队列移除完整更新和溢出标记。
    ///
    /// - `count`  传 [`Self::peek`] 返回并且实际交付的条数，允许为 0。两步之间不能修改队列。
    ///
    /// 成功返回 `Ok(())`。越过已有记录或拆开整组更新返回 [`InputError::InvalidCommit`]，队列不变。
    pub fn commit(&mut self, count: usize) -> Result<(), InputError> {
        // 只移除已交付的完整组。条数和边界由内部事件队列检查。
        self.queue.commit(count)
    }
    /// 返回已提交且未消费的记录条数。
    pub fn pending(&self) -> usize {
        // 这里只读取本地计数，不轮询设备，也不把半组更新算进去。
        self.queue.pending()
    }
    /// 向这个输入设备确认中断，不取走事件。内核仍需分派平台中断并唤醒等待任务。
    pub fn ack_interrupt(&mut self) {
        // 只确认设备中断，忽略上游返回值。真正取走事件要等 poll。
        let _ = self.device.ack_interrupt();
    }
    /// 查询某一事件类型的能力位图。
    ///
    /// - `event_type`  设备事件类别，取值为一个无符号字节。0 表示同步，1 表示按键。
    /// - `out`（写出）  可写的字节切片，最多复制切片能装下的部分。传空切片可只查长度。
    ///
    /// 成功返回设备报告的完整字节数，它可以大于切片长度。读取时取两者的较小值。查询失败返回 [`InputError::UnsupportedKeyboard`]。
    pub fn query_event_codes(&mut self, event_type: u8, out: &mut [u8]) -> Result<u8, InputError> {
        // 选择事件能力位图，再指定事件类别。沿用上游报告的完整长度，让调用者能发现输出区是否过短。
        self.device
            .query_config_select(InputConfigSelect::EvBits, event_type, out)
            .map_err(|_| InputError::UnsupportedKeyboard)
    }
}

/// 检查 `bitmap` 中从 0 编号的第 `bit` 位。只有位图包含对应字节且目标位为 1 时才返回 `true`。
fn bit_is_set(bitmap: &[u8], bit: usize) -> bool {
    // 例如键码 30 位于下标 3 的字节中，从最低位起数是编号为 6 的位。get 避免位图过短时越界。
    bitmap
        .get(bit / 8)
        .is_some_and(|byte| byte & (1 << (bit % 8)) != 0)
}

#[cfg(test)]
extern crate std;

#[cfg(test)]
mod tests {
    use super::*;
    use std::vec::Vec;

    /// 向测试队列 `q` 依次放入值为 `value` 的 A 键事件和 SYN_REPORT，构成一组两条记录的完整更新。
    fn update(q: &mut EventQueue, value: i32) {
        q.push_source(EV_KEY, KEY_A, value, KEYBOARD_SOURCE);
        // 收到同步标记后，前面的按键才会和它一起对读取方可见。
        q.push_source(EV_SYN, SYN_REPORT, 0, KEYBOARD_SOURCE);
    }

    /// 两组按下/释放各有两条，读出四条并检查原始值和相邻序号。
    #[test]
    fn empty_nonblocking_and_ordered_key_pair() {
        let mut q = EventQueue::new();
        let mut out = [EventRecord::default(); 16];
        // 空队列应立即返回 0。随后一次读完按下、释放两组，检查同步记录仍紧跟它所属的按键。
        assert_eq!(q.read(&mut out), Ok(0));
        update(&mut q, 1);
        update(&mut q, 0);
        assert_eq!(q.read(&mut out), Ok(4));
        assert_eq!(
            (out[0].event_type, out[0].code, out[0].value),
            (EV_KEY, KEY_A, 1)
        );
        assert_eq!((out[1].event_type, out[1].code), (EV_SYN, SYN_REPORT));
        assert_eq!(out[0].sequence.wrapping_add(1), out[1].sequence);
        assert_eq!(
            (out[2].event_type, out[2].code, out[2].value),
            (EV_KEY, KEY_A, 0)
        );
    }

    /// 32 组恰好占满 64 条，下一组使丢弃数成为 66，随后应可重新接收。
    #[test]
    fn overflow_discards_pending_whole_updates_and_recovers() {
        let mut q = EventQueue::new();
        // 每组两条，先恰好填满环。第 33 组不能拆开，交付时只剩一条报告 66 条损失的标记。
        for _ in 0..32 {
            update(&mut q, 1);
        }
        update(&mut q, 0);
        let mut out = [EventRecord::default(); 16];
        assert_eq!(q.read(&mut out), Ok(1));
        assert_eq!(out[0].event_type, OVERFLOW_TYPE);
        assert_eq!(out[0].flags, OVERFLOW_FLAG);
        assert_eq!(out[0].value, 66);
        // 读走溢出标记后，新到的按键和同步事件应当能照常成组交付。
        update(&mut q, 1);
        assert_eq!(q.read(&mut out), Ok(2));
        assert_eq!(out[0].event_type, EV_KEY);
        assert_eq!(out[1].event_type, EV_SYN);
    }

    /// 验证超长更新立即撤下旧记录，并在同步标记到达后一次报告整组损失。

    #[test]
    fn discard_previous_updates_as_soon_as_current_one_is_too_long() {
        let mut q = EventQueue::new();
        update(&mut q, 1);
        // 先保留一组两条旧记录，再送入 17 个没有同步标记的按键。第 17 个按键会使暂存区溢出。
        for _ in 0..17 {
            q.push_source(EV_KEY, KEY_A, 1, KEYBOARD_SOURCE);
        }
        let mut out = [EventRecord::default(); 16];
        assert_eq!(q.peek(&mut out).unwrap(), 0);
        // 到这里才收到新组的结束标记。2 条旧记录、17 条按键和 1 条同步记录共占用前 20 个序号。
        q.push_source(EV_SYN, SYN_REPORT, 0, KEYBOARD_SOURCE);
        assert_eq!(q.peek(&mut out).unwrap(), 1);
        assert_eq!(out[0].value, 20);
        assert_eq!(out[0].sequence, 20);
    }

    /// 同步记录本身恰好是第 17 条时，也要丢弃整组，随后能正常接收下一组。
    #[test]
    fn overlong_source_update_is_discarded_until_terminator() {
        let mut q = EventQueue::new();
        // 16 个按键已经用满暂存区，最后的同步记录既触发超长判定又结束本组丢弃。
        for _ in 0..16 {
            q.push_source(EV_KEY, KEY_A, 1, KEYBOARD_SOURCE);
        }
        q.push_source(EV_SYN, SYN_REPORT, 0, KEYBOARD_SOURCE);
        let mut out = [EventRecord::default(); 16];
        assert_eq!(q.read(&mut out), Ok(1));
        assert_eq!(out[0].event_type, OVERFLOW_TYPE);
        assert_eq!(out[0].value, 17);
        // 这里不应再等另一个同步标记来结束丢弃，下一组应能立即交付。
        update(&mut q, 0);
        assert_eq!(q.read(&mut out), Ok(2));
    }

    /// 用非对称字节的序号和负事件值验证每个字段的小端偏移。
    #[test]
    fn record_layout_is_explicit_little_endian() {
        let event = EventRecord {
            event_type: 1,
            code: 30,
            value: -1,
            source: 1,
            flags: 0,
            sequence: 0x12345678,
        };
        let mut bytes = [0; 16];
        event.encode_le(&mut bytes);
        // 逐字节比较，-1 的四个字节都为 255，序号的最低字节 0x78 应放在最后四字节的开头。
        assert_eq!(
            &bytes,
            &[
                1, 0, 30, 0, 255, 255, 255, 255, 1, 0, 0, 0, 0x78, 0x56, 0x34, 0x12
            ]
        );
    }

    /// 容量不足放不下完整两条时保留队列，容量为零则拒绝请求。
    #[test]
    fn event_queue_reports_bounded_complete_output() {
        let mut q = EventQueue::new();
        update(&mut q, 1);
        let mut out = [EventRecord::default(); 1];
        // 一条的位置放不下两条组成的更新，应返回 0 并保留队首。空切片则直接报告容量错误。
        assert_eq!(q.read(&mut out), Ok(0));
        assert_eq!(q.pending(), 2);
        assert_eq!(q.read(&mut []), Err(InputError::InvalidCapacity));
        let mut records = Vec::new();
        let mut out = [EventRecord::default(); 16];
        // 换成足够大的缓冲区后再读，只取返回条数对应的有效前缀。
        let count = q.read(&mut out).unwrap();
        records.extend_from_slice(&out[..count]);
        assert_eq!(records.len(), 2);
    }

    /// 连续窥看应得到同一组四条记录，显式提交后队列才变空。
    #[test]
    fn peek_is_repeatable_until_caller_commits_complete_updates() {
        let mut q = EventQueue::new();
        update(&mut q, 1);
        update(&mut q, 0);
        let mut out = [EventRecord::default(); 16];

        // 第一次预览后仍有四条待取。第二次可以原样重试，直到明确提交才释放队首。
        assert_eq!(q.peek(&mut out), Ok(4));
        assert_eq!(q.pending(), 4);
        assert_eq!(
            (out[0].event_type, out[0].code, out[0].value),
            (EV_KEY, KEY_A, 1)
        );
        assert_eq!(q.peek(&mut out), Ok(4));
        assert_eq!(q.commit(4), Ok(()));
        assert_eq!(q.pending(), 0);
        assert_eq!(q.peek(&mut out), Ok(0));
    }

    /// 一组由按键和同步记录组成。只提交按键应失败，两条记录仍能完整取走。

    #[test]
    fn commit_rejects_a_partial_update_without_consuming_it() {
        let mut q = EventQueue::new();
        update(&mut q, 1);

        // 先故意把更新拆开，再检查失败没有推进队首，最后一次性提交同一组。
        assert_eq!(q.commit(1), Err(InputError::InvalidCommit));
        assert_eq!(q.pending(), 2);
        let mut out = [EventRecord::default(); 16];
        assert_eq!(q.peek(&mut out), Ok(2));
        assert_eq!(q.commit(2), Ok(()));
    }

    /// 33 组共 66 条触发一个可重复窥看、仅可消费一次的溢出标记。
    #[test]
    fn overflow_marker_remains_one_shot_only_after_commit() {
        let mut q = EventQueue::new();
        // 33 组共 66 条，前 32 组占满环，最后一组使它们全部变成一条损失报告。
        for _ in 0..33 {
            update(&mut q, 1);
        }
        let mut out = [EventRecord::default(); 16];

        assert_eq!(q.peek(&mut out), Ok(1));
        assert_eq!(
            (out[0].event_type, out[0].code, out[0].value, out[0].flags),
            (OVERFLOW_TYPE, OVERFLOW_CODE, 66, OVERFLOW_FLAG)
        );
        // 预览损失报告不会消费它。提交后才能确认队列为空，并继续验证普通按键的交付。
        assert_eq!(q.pending(), 1);
        assert_eq!(q.peek(&mut out), Ok(1));
        assert_eq!(q.commit(1), Ok(()));
        assert_eq!(q.pending(), 0);
        update(&mut q, 0);
        assert_eq!(q.peek(&mut out), Ok(2));
        assert_eq!(
            (out[0].event_type, out[0].code, out[0].value),
            (EV_KEY, KEY_A, 0)
        );
        assert_eq!(q.commit(2), Ok(()));
    }
}
