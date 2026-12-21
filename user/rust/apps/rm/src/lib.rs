// SPDX-License-Identifier: MIT
#![no_std]

use oslab_app::{abi, argv_bytes, file_delete, valid_file_name, write_all};

const USAGE: &[u8] = b"usage: rm NAME\n";
const INVALID_NAME: &[u8] = b"rm: invalid name\n";
const NOT_FOUND: &[u8] = b"rm: file not found\n";
const DELETE_FAILED: &[u8] = b"rm: delete failed\n";

/// 取出唯一的文件名参数并删除文件。`argc` 包括 `argv[0]`，所以这里应为 2。
///
/// # Safety
/// 内核在用户栈上准备的参数表及字符串在调用期间必须有效。
pub unsafe fn run(argc: usize, argv: *const *const u8) -> i32 {
    if argc != 2 || argv.is_null() {
        let _ = write_all(USAGE);
        return 2;
    }
    let Some(name) = (unsafe { argv_bytes(argc, argv, 1) }) else {
        let _ = write_all(USAGE);
        return 2;
    };
    if !valid_file_name(name) {
        let _ = write_all(INVALID_NAME);
        return 1;
    }
    match file_delete(name) {
        0 => 0,
        error if error == -abi::ENOENT => {
            let _ = write_all(NOT_FOUND);
            1
        }
        _ => {
            let _ = write_all(DELETE_FAILED);
            1
        }
    }
}
