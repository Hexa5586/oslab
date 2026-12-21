// SPDX-License-Identifier: MIT
use crate::raw;

/// 创建 [`LineReader`] 时检查缓冲区。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum LineInitError {
    /// 至少要留出一个位置存放结尾的 NUL。
    EmptyBuffer,
}

/// 每次 [`LineReader::poll`] 返回时，先用这个结果判断有没有读到行尾。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum LineResult {
    /// 还没读到行尾，下次继续。
    Pending,
    /// 已读到完整的一行，缓冲区里不含行尾。
    Ready,
    /// 行太长，已丢掉多余字节并读过行尾。
    Overflow,
    /// 刚读到 NUL。保留已有内容，下次接着读同一行。
    Nul,
}

/// 一行可以分几次到达。每次轮询都用同一个读取器，它一直借用这块缓冲区。
pub struct LineReader<'buffer> {
    buffer: &'buffer mut [u8],
    length: usize,
    discarding: bool,
    ready: bool,
    skip_lf: bool,
}

impl<'buffer> LineReader<'buffer> {
    /// 准备一个空行。读取器在整个使用期间独占借用这块缓冲区。
    ///
    /// - `buffer`（写出）  用来存放读入的字节，无须事先清零。至少 1 字节，容量包括末尾的零。长度为 1 时只能装空行，长度为 64 时最多放 63 字节正文。
    ///
    /// 成功时将首字节清零并返回读取器。空切片返回 [`LineInitError::EmptyBuffer`]，不写缓冲区。
    pub fn new(buffer: &'buffer mut [u8]) -> Result<Self, LineInitError> {
        if buffer.is_empty() {
            return Err(LineInitError::EmptyBuffer);
        }
        buffer[0] = 0;
        Ok(Self {
            buffer,
            length: 0,
            discarding: false,
            ready: false,
            skip_lf: false,
        })
    }

    /// 当前已经存下的字节数，不计结尾的 NUL。
    pub const fn len(&self) -> usize {
        self.length
    }

    /// 当前没有存下任何字节。空行也可以返回 [`LineResult::Ready`]。
    pub const fn is_empty(&self) -> bool {
        self.length == 0
    }

    /// 借用当前已保存的正文，空行对应空切片。
    ///
    /// 返回 `self.len()` 个字节，不含行尾和结尾的 NUL。输入可能不是合法的 UTF-8。
    ///
    /// 切片借用 `self`。若数据还要留到下一次 [`Self::poll`] 之后，请先复制。
    pub fn line(&self) -> &[u8] {
        &self.buffer[..self.length]
    }

    /// 当前内容，包含末尾的 NUL，便于交给需要 C 字符串的函数。
    pub fn nul_terminated(&self) -> &[u8] {
        &self.buffer[..=self.length]
    }

    // 保留 skip_lf。上一行以 CR 结束时，配对的 LF 可能还没到。
    fn begin_next_line(&mut self) {
        self.length = 0;
        self.discarding = false;
        self.ready = false;
        self.buffer[0] = 0;
    }

    /// 从上次停下的位置继续读。没有新输入时立即返回。
    ///
    /// - `self`（读写）  同一个读取器。CR、LF、CRLF 都能结束一行，BS 和 DEL 每次删一个已存的字节。
    ///
    /// [`LineResult::Pending`] 表示继续等，[`LineResult::Nul`] 表示遇到零字节，两者都保留当前内容。
    /// [`LineResult::Ready`] 表示整行可用，[`LineResult::Overflow`] 表示仅保留前缀，余下字节已丢弃到行尾。
    ///
    /// 后两种情况请先用 [`Self::line`] 取走内容，下次轮询会清空这一行。
    pub fn poll(&mut self) -> LineResult {
        if self.ready {
            self.begin_next_line();
        }

        loop {
            let Some(byte) = raw::try_get() else {
                return LineResult::Pending;
            };

            // 若 CR 后面跟着普通字符，就把它当成下一行的第一个字节。
            if self.skip_lf {
                self.skip_lf = false;
                if byte == b'\n' {
                    continue;
                }
            }

            if byte == b'\r' || byte == b'\n' {
                let result = if self.discarding {
                    LineResult::Overflow
                } else {
                    LineResult::Ready
                };
                if byte == b'\r' {
                    self.skip_lf = true;
                }
                self.discarding = false;
                self.ready = true;
                return result;
            }

            // 长行的后半截不能变成一条新命令。溢出后连退格也一并丢弃。
            if self.discarding {
                continue;
            }
            if byte == 0 {
                return LineResult::Nul;
            }
            if byte == 0x08 || byte == 0x7f {
                if self.length != 0 {
                    self.length -= 1;
                    self.buffer[self.length] = 0;
                }
                continue;
            }

            if self.length >= self.buffer.len() - 1 {
                self.discarding = true;
                continue;
            }
            self.buffer[self.length] = byte;
            self.length += 1;
            self.buffer[self.length] = 0;
        }
    }
}
