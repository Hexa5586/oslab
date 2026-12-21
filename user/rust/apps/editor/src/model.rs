// SPDX-License-Identifier: MIT
//! 编辑模型只借用入口提供的静态文件槽；终端字节解码和文件位置均不分配内存。

pub const WIDTH: usize = 30;
pub const TEXT_ROWS: usize = 28;
const COMMAND_CAPACITY: usize = 16;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    Normal,
    Insert,
    Command,
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Action {
    None,
    Save(bool),
    Quit(bool),
}
#[derive(Clone, Copy)]
enum Escape {
    None,
    Prefix(Mode, usize),
    Sequence(Mode, usize, bool),
}

pub struct Editor<'a> {
    pub buffer: &'a mut [u8],
    pub length: usize,
    pub cursor: usize,
    pub dirty: bool,
    pub mode: Mode,
    pub top: usize,
    pub left: usize,
    pub message: &'static [u8],
    pub command: [u8; COMMAND_CAPACITY],
    pub command_len: usize,
    escape: Escape,
    delete_pending: bool,
    after_cr: bool,
}

impl<'a> Editor<'a> {
    /// 在已经装入文件的缓冲区上开始编辑。初始光标位于文件开头，进入普通模式。
    ///
    /// - `buffer`（读写）  编辑器独占的可写缓冲区，前 `length` 个字节存放已有正文，其余空间留给插入。编辑器存活期间不能另作他用。
    /// - `length`  已有正文字节数，从 0 到 `buffer.len()`，不含额外的结尾零。构造时不检查该长度。
    ///
    /// 返回未标记为修改的编辑器，构造时不复制正文。
    pub fn new(buffer: &'a mut [u8], length: usize) -> Self {
        Self {
            buffer,
            length,
            cursor: 0,
            dirty: false,
            mode: Mode::Normal,
            top: 0,
            left: 0,
            message: b"",
            command: [0; COMMAND_CAPACITY],
            command_len: 0,
            escape: Escape::None,
            delete_pending: false,
            after_cr: false,
        }
    }
    /// 查找当前位置所在行的开头。
    ///
    /// - `position`  从文件开头算起的字节位置，0 到 `self.length`，含文件末尾。
    ///
    /// 返回本行首字节的偏移量。如果前面没有换行，返回 0。
    pub fn start(&self, position: usize) -> usize {
        let mut at = position;
        while at > 0 && self.buffer[at - 1] != b'\n' {
            at -= 1;
        }
        at
    }
    /// 从当前位置向后找本行的结束位置。
    ///
    /// - `position`  正文中的字节位置，范围为 `0..=self.length`。
    ///
    /// 返回下一处换行符的偏移量。没有换行时返回 `self.length`。结果不计入该行正文。
    pub fn end(&self, position: usize) -> usize {
        let mut at = position;
        while at < self.length && self.buffer[at] != b'\n' {
            at += 1;
        }
        at
    }
    /// 计算从行首到光标的显示列数，首列为 0。
    ///
    /// - `start`  本行起点的字节位置，取 [`Self::start`] 的返回值。
    /// - `position`  光标的字节位置，应与 `start` 在同一行。要求 `start <= position <= self.length`。
    ///
    /// 统计左闭右开区间 `start..position` 的显示宽度。制表符推进到下一个 4 的倍数，其他每个字节算一列。
    pub fn column(&self, start: usize, position: usize) -> usize {
        let mut column = 0;
        for &byte in &self.buffer[start..position] {
            column += if byte == b'\t' { 4 - column % 4 } else { 1 };
        }
        column
    }
    fn limit(&self, start: usize) -> usize {
        let end = self.end(start);
        if self.mode == Mode::Insert || end == start {
            end
        } else {
            end - 1
        }
    }
    fn normalize(&mut self) {
        self.cursor = self.cursor.min(self.length);
        self.cursor = self.cursor.min(self.limit(self.start(self.cursor)));
    }
    fn insert(&mut self, byte: u8) -> bool {
        if self.length == self.buffer.len() {
            self.message = b"editor: full";
            return false;
        }
        self.buffer
            .copy_within(self.cursor..self.length, self.cursor + 1);
        self.buffer[self.cursor] = byte;
        self.cursor += 1;
        self.length += 1;
        self.dirty = true;
        true
    }
    fn remove(&mut self, start: usize, end: usize) {
        if start == end {
            return;
        }
        self.buffer.copy_within(end..self.length, start);
        self.length -= end - start;
        self.cursor = start;
        self.dirty = true;
        self.normalize();
    }
    fn move_key(&mut self, key: u8) {
        let start = self.start(self.cursor);
        match key {
            b'D' => self.cursor = self.cursor.saturating_sub(1).max(start),
            b'C' => self.cursor = (self.cursor + 1).min(self.limit(start)),
            b'A' | b'B' => {
                let column = self.column(start, self.cursor);
                let target = if key == b'A' {
                    if start == 0 {
                        return;
                    }
                    self.start(start - 1)
                } else {
                    let end = self.end(start);
                    if end == self.length {
                        return;
                    }
                    end + 1
                };
                let limit = self.limit(target);
                let mut at = target;
                // 单遍累计显示列；长行上下移动不反复扫描前缀。
                let mut visual = 0;
                while at < limit {
                    let width = if self.buffer[at] == b'\t' {
                        4 - visual % 4
                    } else {
                        1
                    };
                    if visual + width > column {
                        break;
                    }
                    visual += width;
                    at += 1;
                }
                self.cursor = at;
            }
            _ => {}
        }
    }
    fn normal(&mut self, key: u8) -> Action {
        if self.delete_pending {
            self.delete_pending = false;
            if key == b'd' {
                let start = self.start(self.cursor);
                let end = self.end(start);
                // 中间行连同后继换行删除；末行连同前继换行删除，避免留下空尾行。
                if end < self.length {
                    self.remove(start, end + 1);
                } else if start > 0 {
                    self.remove(start - 1, end);
                } else {
                    self.remove(start, end);
                }
                return Action::None;
            }
        }
        match key {
            b'h' => self.move_key(b'D'),
            b'j' => self.move_key(b'B'),
            b'k' => self.move_key(b'A'),
            b'l' => self.move_key(b'C'),
            b'0' => self.cursor = self.start(self.cursor),
            b'$' => self.cursor = self.limit(self.start(self.cursor)),
            b'i' => self.mode = Mode::Insert,
            b'a' => {
                self.cursor = (self.cursor + 1).min(self.end(self.cursor));
                self.mode = Mode::Insert;
            }
            b'o' => {
                let end = self.end(self.cursor);
                let position = if end < self.length { end + 1 } else { end };
                // 满槽时 o 不改变光标/模式；创建新行是一次原子修改。
                if self.length == self.buffer.len() {
                    self.message = b"editor: full";
                } else {
                    self.cursor = position;
                    self.mode = Mode::Insert;
                    self.insert(b'\n');
                    if end < position {
                        self.cursor = position;
                    }
                }
            }
            b'x' if self.cursor < self.end(self.cursor) => {
                self.remove(self.cursor, self.cursor + 1)
            }
            b'd' => self.delete_pending = true,
            b':' => {
                self.mode = Mode::Command;
                self.command_len = 0;
            }
            _ => {}
        }
        Action::None
    }
    fn command_key(&mut self, key: u8) -> Action {
        match key {
            b'\r' | b'\n' => {
                self.mode = Mode::Normal;
                let action = match &self.command[..self.command_len] {
                    b"w" => Action::Save(false),
                    b"wq" => Action::Save(true),
                    b"q!" => Action::Quit(true),
                    b"q" if !self.dirty => Action::Quit(false),
                    b"q" => {
                        self.message = b"editor: unsaved; use :w/:q!";
                        Action::None
                    }
                    _ => {
                        self.message = b"editor: unknown command";
                        Action::None
                    }
                };
                self.command_len = 0;
                return action;
            }
            8 | 127 => self.command_len = self.command_len.saturating_sub(1),
            b' '..=b'~' if self.command_len < COMMAND_CAPACITY => {
                self.command[self.command_len] = key;
                self.command_len += 1;
            }
            _ => {}
        }
        Action::None
    }
    /// 根据刚才那次文件写入的结果更新编辑器。
    ///
    /// - `success`  仅当 `file_write` 返回 0 时传 `true`，失败时传 `false`。
    ///
    /// 两种结果都会更新提示。只有写入成功才清除 `dirty`，失败不丢掉尚未保存的改动。
    pub fn saved(&mut self, success: bool) {
        if success {
            self.dirty = false;
            self.message = b"editor: saved";
        } else {
            self.message = b"editor: save failed";
        }
    }
    /// 依次处理从终端收到的一个字节。方向键的多字节序列分次传入。
    ///
    /// - `self`（读写）  保留当前模式、光标位置及尚未接收完整的按键序列。
    /// - `key`  原始字节，范围为 0 到 255。回车后紧跟的换行不会再次触发输入。
    ///
    /// 返回 [`Action::None`] 时继续读。`Save(true)` 表示保存成功后退出，`Quit(true)` 表示放弃修改退出。
    pub fn key(&mut self, key: u8) -> Action {
        let skip_lf = self.after_cr && key == b'\n';
        self.after_cr = key == b'\r';
        if skip_lf {
            return Action::None;
        }
        // read 会阻塞。按下 Esc 就先回普通模式，不能为了猜方向键一直等下一个字节。
        // 收齐方向键序列后再恢复原来的模式和光标。未知的 CSI 或 SS3 序列
        // 一起略过，免得其中的数字被误写进文件。
        match self.escape {
            Escape::Prefix(mode, cursor) if matches!(key, b'[' | b'O') => {
                self.escape = Escape::Sequence(mode, cursor, key == b'O');
                return Action::None;
            }
            Escape::Sequence(mode, cursor, ss3) => {
                if matches!(key, b'A'..=b'D') {
                    self.escape = Escape::None;
                    self.mode = mode;
                    self.cursor = cursor;
                    self.delete_pending = false;
                    self.move_key(key);
                    return Action::None;
                }
                if ss3 || (0x40..=0x7e).contains(&key) {
                    self.escape = Escape::None;
                    return Action::None;
                }
                if (0x20..=0x3f).contains(&key) {
                    return Action::None;
                }
                self.escape = Escape::None;
            }
            Escape::Prefix(_, _) => self.escape = Escape::None,
            Escape::None => {}
        }
        if key == 27 {
            self.escape = Escape::Prefix(self.mode, self.cursor);
            if self.mode == Mode::Insert && self.cursor > self.start(self.cursor) {
                self.cursor -= 1;
            }
            self.mode = Mode::Normal;
            self.delete_pending = false;
            self.message = b"";
            self.normalize();
            return Action::None;
        }
        self.message = b"";
        match self.mode {
            Mode::Normal => self.normal(key),
            Mode::Command => self.command_key(key),
            Mode::Insert => {
                match key {
                    b'\r' | b'\n' => {
                        self.insert(b'\n');
                    }
                    b'\t' | b' '..=b'~' => {
                        self.insert(key);
                    }
                    8 | 127 if self.cursor > 0 => self.remove(self.cursor - 1, self.cursor),
                    _ => {}
                }
                Action::None
            }
        }
    }
    /// 移动可见区域，让当前光标出现在正文窗口内。
    ///
    /// - `self`（读写）  光标的字节位置须在 `0..=self.length` 内。调用会更新窗口上边界和左边界。
    ///
    /// 返回屏幕上的行号和列号，两者从 1 开始。行号在 `1..=TEXT_ROWS`，列号在 `1..=WIDTH`。
    pub fn viewport(&mut self) -> (usize, usize) {
        let mut line = 0;
        for &byte in &self.buffer[..self.cursor] {
            if byte == b'\n' {
                line += 1;
            }
        }
        if line < self.top {
            self.top = line;
        }
        if line >= self.top + TEXT_ROWS {
            self.top = line + 1 - TEXT_ROWS;
        }
        let column = self.column(self.start(self.cursor), self.cursor);
        if column < self.left {
            self.left = column;
        }
        if column >= self.left + WIDTH {
            self.left = column + 1 - WIDTH;
        }
        (line - self.top + 1, column - self.left + 1)
    }
}
