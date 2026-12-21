// SPDX-License-Identifier: MIT
#![no_std]

use oslab_app::{abi, argv_bytes, file_create, file_read, file_write, valid_file_name, write_all};
mod model;
use model::{Action, Editor, Mode, TEXT_ROWS, WIDTH};

fn read_byte() -> i64 {
    let mut byte = 0;
    match unsafe { oslab_app::basic::oslab_rust_sys_read(0, &mut byte, 1) } {
        1 => byte as i64,
        0 => -1,
        _ => -2,
    }
}

// 文件里的控制字节保留在内存里，屏幕上用 ? 代替，免得被终端当成控制序列。
// 每行先定位再写满 30 格，整帧画好以后才把光标放回编辑位置。
struct Frame {
    bytes: [u8; 2048],
    length: usize,
}
impl Frame {
    fn new() -> Self {
        Self {
            bytes: [0; 2048],
            length: 0,
        }
    }
    fn push(&mut self, bytes: &[u8]) {
        self.bytes[self.length..self.length + bytes.len()].copy_from_slice(bytes);
        self.length += bytes.len();
    }
    fn number(&mut self, mut value: usize) {
        let mut digits = [0; 20];
        let mut start = digits.len();
        loop {
            start -= 1;
            digits[start] = b'0' + (value % 10) as u8;
            value /= 10;
            if value == 0 {
                break;
            }
        }
        self.push(&digits[start..]);
    }
    fn position(&mut self, row: usize, column: usize) {
        self.push(b"\x1b[");
        self.number(row);
        self.push(b";");
        self.number(column);
        self.push(b"H");
    }
    fn row(&mut self, row: usize, contents: &[u8]) {
        self.position(row, 1);
        let length = contents.len().min(WIDTH);
        self.push(&contents[..length]);
        for _ in length..WIDTH {
            self.push(b" ");
        }
    }
}
fn render(editor: &mut Editor<'_>, name: &[u8]) -> bool {
    let (cursor_row, cursor_column) = editor.viewport();
    let mut frame = Frame::new();
    frame.push(b"\x1b[?25l");
    let mut start = 0;
    for _ in 0..editor.top {
        start = editor.end(start);
        if start < editor.length {
            start += 1;
        }
    }
    let mut exists = true;
    for row in 1..=TEXT_ROWS {
        let mut cells = [b' '; WIDTH];
        if exists {
            let end = editor.end(start);
            let mut column = 0;
            for &byte in &editor.buffer[start..end] {
                let width = if byte == b'\t' { 4 - column % 4 } else { 1 };
                for offset in 0..width {
                    let at = column + offset;
                    if at >= editor.left && at < editor.left + WIDTH {
                        cells[at - editor.left] = if byte == b'\t' {
                            b' '
                        } else if (b' '..=b'~').contains(&byte) {
                            byte
                        } else {
                            b'?'
                        };
                    }
                }
                column += width;
            }
            exists = end < editor.length;
            start = if exists { end + 1 } else { end };
        } else {
            cells[0] = b'~';
        }
        frame.row(row, &cells);
    }
    let mut status = [b' '; WIDTH];
    let mode: &[u8] = match editor.mode {
        Mode::Normal => b"NORMAL ",
        Mode::Insert => b"INSERT ",
        Mode::Command => b"COMMAND ",
    };
    status[..mode.len()].copy_from_slice(mode);
    status[mode.len()] = if editor.dirty { b'*' } else { b'-' };
    let name_start = mode.len() + 2;
    let name_length = name.len().min(WIDTH - name_start);
    status[name_start..name_start + name_length].copy_from_slice(&name[..name_length]);
    frame.push(b"\x1b[7m");
    frame.row(29, &status);
    frame.push(b"\x1b[0m");
    if editor.mode == Mode::Command {
        let mut command = [b' '; WIDTH];
        command[0] = b':';
        command[1..1 + editor.command_len].copy_from_slice(&editor.command[..editor.command_len]);
        frame.row(30, &command);
        frame.position(30, editor.command_len + 2);
    } else {
        frame.row(30, editor.message);
        frame.position(cursor_row, cursor_column);
    }
    frame.push(b"\x1b[?25h");
    write_all(&frame.bytes[..frame.length])
}
fn finish(status: i32, diagnostic: &[u8]) -> i32 {
    // 无论正常退出、输入结束还是输出错误，都尝试恢复主屏幕与可见光标。
    let restored = write_all(b"\x1b[0m\x1b[?25h\x1b[?1049l");
    let reported = write_all(diagnostic);
    if restored && reported { status } else { 1 }
}

/// 打开或创建文件。文件内容放进调用者提供的缓冲区，退出时恢复原屏幕和光标。
pub fn session(name: &[u8], buffer: &mut [u8]) -> i32 {
    if !valid_file_name(name) {
        let _ = write_all(b"editor: invalid name\n");
        return 1;
    }
    let result = file_read(name, buffer);
    let length = if result >= 0 && result as usize <= buffer.len() {
        if !write_all(b"editor: opened\n") {
            return 1;
        }
        result as usize
    } else if result == -abi::EMSGSIZE {
        let _ = write_all(b"editor: file too large\n");
        return 1;
    } else if result == -abi::ENOENT {
        if file_create(name) != 0 {
            let _ = write_all(b"editor: open failed\n");
            return 1;
        }
        if !write_all(b"editor: created\n") {
            return 1;
        }
        0
    } else {
        let _ = write_all(b"editor: open failed\n");
        return 1;
    };
    let mut editor = Editor::new(buffer, length);
    if !write_all(b"\x1b[?1049h\x1b[2J") {
        return finish(1, b"editor: output failed\n");
    }
    loop {
        if !render(&mut editor, name) {
            return finish(1, b"editor: output failed\n");
        }
        let key = read_byte();
        if key < 0 {
            return if key == -2 {
                finish(1, b"editor: input failed\n")
            } else if editor.dirty {
                finish(1, b"editor: input ended with unsaved changes\n")
            } else {
                finish(0, b"editor: exited\n")
            };
        }
        match editor.key(key as u8) {
            Action::None => {}
            Action::Save(quit) => {
                let success = file_write(name, &editor.buffer[..editor.length]) == 0;
                editor.saved(success);
                if success && quit {
                    return finish(0, b"editor: saved\neditor: exited\n");
                }
            }
            Action::Quit(discard) => {
                return finish(
                    0,
                    if discard && editor.dirty {
                        b"editor: discarded\neditor: exited\n"
                    } else {
                        b"editor: exited\n"
                    },
                );
            }
        }
    }
}

/// 从参数表里取文件名，把静态缓冲区交给这一次编辑会话。
///
/// # Safety
/// 内核准备的 `argv` 必须在调用期间有效，含 `argc` 个以 NUL 结尾的字符串指针。
pub unsafe fn run(argc: usize, argv: *const *const u8, buffer: &mut [u8]) -> i32 {
    if argc != 2 || argv.is_null() {
        let _ = write_all(b"usage: editor NAME\n");
        return 2;
    }
    let Some(name) = (unsafe { argv_bytes(argc, argv, 1) }) else {
        let _ = write_all(b"usage: editor NAME\n");
        return 2;
    };
    session(name, buffer)
}
