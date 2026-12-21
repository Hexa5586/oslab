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
/// 内核内的事件值；用户线格式由 encode_le 明确编码，不直接复制 Rust 结构体内存。
pub struct EventRecord {
    /// evdev 事件类型，或溢出标记类型。
    pub event_type: u16,
    /// 类型内的事件编号，例如键码。
    pub code: u16,
    /// 设备事件值；溢出标记中表示丢弃的记录数量。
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
    /// 读取缓冲不是允许的 1..=16 条记录容量。
    InvalidCapacity,
    /// 消费数量超出快照或切断一次完整更新。
    InvalidCommit,
}

/// 固定容量事件队列：只在 SYN_REPORT 后公开完整更新，不向读取方暴露半组事件。
/// 队列或单组更新溢出时以一个合成标记报告丢失，恢复后继续接收。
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
    /// 创建空队列；记录区内嵌在对象中，不需要额外堆分配。
    pub const fn new() -> Self {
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

    // 更新必须整体放入队列，空间不足时清除旧记录并报告溢出，不保留半组。
    /// 将暂存的完整更新提交到环形队列。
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

    /// 用一条合成的溢出记录报告累积损失，再开始接收新更新。
    fn finish_overflow(&mut self) {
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
        self.sequence = self.sequence.wrapping_add(1);
        self.dropping_update = false;
        self.dropped_in_update = 0;
    }

    /// 追加单条记录到队尾。调用者已确认容量足够。
    fn append(&mut self, record: EventRecord) {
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
        let count = self.peek(out)?;
        self.commit(count)?;
        Ok(count)
    }

    /// 从队首相对偏移 offset 查找下一组的长度，没有终止标记时返回零。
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

    /// 将队首按环容量向前推进 count 条，调用者已验证消费边界。
    fn consume(&mut self, count: usize) {
        self.head = (self.head + count) % QUEUE_CAPACITY;
        self.len -= count;
    }

    /// 已提交可见的记录数，不包含未收到 SYN_REPORT 的暂存更新。
    pub const fn pending(&self) -> usize {
        self.len
    }
}

impl Default for EventQueue {
    /// 默认值与 new 相同，暂存和可见队列均为空。
    fn default() -> Self {
        Self::new()
    }
}

/// 上游 VirtIOInput 的轮询包装，持有设备和完整更新队列；Hal 的 DMA 条件由内核保证。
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
        while seen < 32 {
            let Some(event) = self.device.pop_pending_event() else {
                break;
            };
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
        self.queue.peek(out)
    }

    /// 成功交付后，从同一队列移除完整更新和溢出标记。
    ///
    /// - `count`  传 [`Self::peek`] 返回并且实际交付的条数，允许为 0。两步之间不能修改队列。
    ///
    /// 成功返回 `Ok(())`。越过已有记录或拆开整组更新返回 [`InputError::InvalidCommit`]，队列不变。
    pub fn commit(&mut self, count: usize) -> Result<(), InputError> {
        self.queue.commit(count)
    }
    /// 返回已提交且未消费的记录条数。
    pub fn pending(&self) -> usize {
        self.queue.pending()
    }
    /// 向这个输入设备确认中断，不取走事件。内核仍需分派平台中断并唤醒等待任务。
    pub fn ack_interrupt(&mut self) {
        let _ = self.device.ack_interrupt();
    }
    /// 查询某一事件类型的能力位图。
    ///
    /// - `event_type`  设备事件类别，取值为一个无符号字节。0 表示同步，1 表示按键。
    /// - `out`（写出）  可写的字节切片，最多复制切片能装下的部分。传空切片可只查长度。
    ///
    /// 成功返回设备报告的完整字节数，它可以大于切片长度。读取时取两者的较小值。查询失败返回 [`InputError::UnsupportedKeyboard`]。
    pub fn query_event_codes(&mut self, event_type: u8, out: &mut [u8]) -> Result<u8, InputError> {
        self.device
            .query_config_select(InputConfigSelect::EvBits, event_type, out)
            .map_err(|_| InputError::UnsupportedKeyboard)
    }
}

/// 查询 bitmap 中 bit 对应的能力，缺少该字节视为未设置。
fn bit_is_set(bitmap: &[u8], bit: usize) -> bool {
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

    /// 向 q 注入一条值为 value 的 A 键事件及其 SYN_REPORT。
    fn update(q: &mut EventQueue, value: i32) {
        q.push_source(EV_KEY, KEY_A, value, KEYBOARD_SOURCE);
        q.push_source(EV_SYN, SYN_REPORT, 0, KEYBOARD_SOURCE);
    }

    /// 两组按下/释放各有两条，读出四条并检查原始值和相邻序号。
    #[test]
    fn empty_nonblocking_and_ordered_key_pair() {
        let mut q = EventQueue::new();
        let mut out = [EventRecord::default(); 16];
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
        for _ in 0..32 {
            update(&mut q, 1);
        }
        update(&mut q, 0);
        let mut out = [EventRecord::default(); 16];
        assert_eq!(q.read(&mut out), Ok(1));
        assert_eq!(out[0].event_type, OVERFLOW_TYPE);
        assert_eq!(out[0].flags, OVERFLOW_FLAG);
        assert_eq!(out[0].value, 66);
        update(&mut q, 1);
        assert_eq!(q.read(&mut out), Ok(2));
        assert_eq!(out[0].event_type, EV_KEY);
        assert_eq!(out[1].event_type, EV_SYN);
    }

    /// 16 条记录后才到的终止符是第 17 条，应当丢弃整组并恢复。
    #[test]
    fn discard_previous_updates_as_soon_as_current_one_is_too_long() {
        let mut q = EventQueue::new();
        update(&mut q, 1);
        for _ in 0..17 {
            q.push_source(EV_KEY, KEY_A, 1, KEYBOARD_SOURCE);
        }
        let mut out = [EventRecord::default(); 16];
        assert_eq!(q.peek(&mut out).unwrap(), 0);
        q.push_source(EV_SYN, SYN_REPORT, 0, KEYBOARD_SOURCE);
        assert_eq!(q.peek(&mut out).unwrap(), 1);
        assert_eq!(out[0].value, 20);
        assert_eq!(out[0].sequence, 20);
    }

    #[test]
    fn overlong_source_update_is_discarded_until_terminator() {
        let mut q = EventQueue::new();
        for _ in 0..16 {
            q.push_source(EV_KEY, KEY_A, 1, KEYBOARD_SOURCE);
        }
        q.push_source(EV_SYN, SYN_REPORT, 0, KEYBOARD_SOURCE);
        let mut out = [EventRecord::default(); 16];
        assert_eq!(q.read(&mut out), Ok(1));
        assert_eq!(out[0].event_type, OVERFLOW_TYPE);
        assert_eq!(out[0].value, 17);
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
        assert_eq!(q.read(&mut out), Ok(0));
        assert_eq!(q.pending(), 2);
        assert_eq!(q.read(&mut []), Err(InputError::InvalidCapacity));
        let mut records = Vec::new();
        let mut out = [EventRecord::default(); 16];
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

    /// 提交数只含两条更新中的首条时拒绝，随后应能完整读取。
    #[test]
    fn commit_rejects_a_partial_update_without_consuming_it() {
        let mut q = EventQueue::new();
        update(&mut q, 1);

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
        for _ in 0..33 {
            update(&mut q, 1);
        }
        let mut out = [EventRecord::default(); 16];

        assert_eq!(q.peek(&mut out), Ok(1));
        assert_eq!(
            (out[0].event_type, out[0].code, out[0].value, out[0].flags),
            (OVERFLOW_TYPE, OVERFLOW_CODE, 66, OVERFLOW_FLAG)
        );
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
