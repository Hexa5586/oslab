// SPDX-License-Identifier: MIT
#![no_std]

#[cfg(feature = "graphics-v1")]
mod contract;
#[cfg(feature = "graphics-v1")]
mod abi;

#[cfg(all(feature = "graphics-v1", target_endian = "big"))]
compile_error!("graphics v1 wire records require a little-endian target");

#[cfg(feature = "graphics-v1")]
mod wrappers {
    #[cfg(target_arch = "riscv64")]
    #[inline(always)]
    unsafe fn invoke(number: u64, args: [u64; 6]) -> i64 {
        let mut result = args[0];
        unsafe {
            core::arch::asm!(
                "ecall",
                inlateout("a0") result,
                in("a1") args[1],
                in("a2") args[2],
                in("a3") args[3],
                in("a4") args[4],
                in("a5") args[5],
                in("a6") 0_u64,
                in("a7") number,
                options(nostack),
            );
        }
        result as i64
    }

    #[cfg(not(target_arch = "riscv64"))]
    compile_error!("oslab-graphics-v1 requires RV64");

    fn positive_errno(raw: i64) -> i32 {
        match raw.checked_neg() {
            Some(errno) if errno <= super::contract::ERRNO_MAX as i64 => errno as i32,
            _ => super::contract::ERRNO_EINVAL as i32,
        }
    }

    /// 提交一帧紧排的 BGRA8888 图像。成功时内核已复制整帧，可以复用原数组，实际显示可能稍晚。
    ///
    /// - `pixels`  用户像素缓冲区，逐行从左到右排列。每个像素按蓝、绿、红、透明度的次序占 4 字节。
    /// - `byte_len`  必须等于 `width * height * 4`，不含额外填充。
    /// - `width`  每行 1 到 1280 个像素。
    /// - `height`  每帧 1 到 720 行。
    /// - `format`  本版只接受 1，表示 BGRA8888。
    ///
    /// 成功返回 `Ok(())`。失败在 `Err` 中返回正错误号，例如格式错误为 `Err(22)`。
    ///
    /// # Safety
    /// 在调用期间，保证像素区从首地址开始的 `byte_len` 字节连续可读且内容不变。
    #[inline(never)]
    pub unsafe fn display_submit(
        pixels: *const u8,
        byte_len: u64,
        width: u32,
        height: u32,
        format: u32,
    ) -> Result<(), i32> {
        let raw = unsafe {
            invoke(
                super::contract::SYS_DISPLAY_SUBMIT,
                [pixels as u64, byte_len, width as u64, height as u64, format as u64, 0],
            )
        };
        if raw < 0 {
            Err(positive_errno(raw))
        } else if raw == 0 {
            Ok(())
        } else {
            Err(super::contract::ERRNO_EINVAL as i32)
        }
    }

    /// 非阻塞地读取完整事件组。队列为空或第一组放不下时返回的记录数为 0。
    ///
    /// - `events`（写出）  容纳 `capacity` 条记录的可写数组。每条 16 字节，按 4 字节对齐。
    /// - `capacity`  目标容量，1 到 16，按记录条数计算。传 16 需要 256 字节。
    /// - `flags`  保留标志，本版只接受 0。
    ///
    /// 成功返回 `Ok(记录数)`，至多 `capacity` 条。失败在 `Err` 中返回正错误号。
    ///
    /// # Safety
    /// 直到调用返回都须保留整个输出区供独占写入。只读取本次成功返回的记录。
    #[inline(never)]
    pub unsafe fn input_read(
        events: *mut super::GraphicsEvent,
        capacity: u64,
        flags: u64,
    ) -> Result<usize, i32> {
        let raw = unsafe {
            invoke(
                super::contract::SYS_INPUT_READ,
                [events as u64, capacity, flags, 0, 0, 0],
            )
        };
        if raw < 0 {
            Err(positive_errno(raw))
        } else if raw as u64 <= capacity && raw as u64 <= super::contract::INPUT_MAX_RECORDS {
            Ok(raw as usize)
        } else {
            Err(super::contract::ERRNO_EINVAL as i32)
        }
    }
}

#[cfg(feature = "graphics-v1")]
pub use wrappers::{display_submit, input_read};

#[cfg(feature = "graphics-v1")]
pub use abi::GraphicsEvent;

#[cfg(feature = "graphics-v1")]
pub mod constants {
    pub use super::contract::{
        DISPLAY_HEIGHT_MAX, DISPLAY_HEIGHT_MIN, DISPLAY_WIDTH_MAX, DISPLAY_WIDTH_MIN,
        ERRNO_EFAULT, ERRNO_EINVAL, ERRNO_EOVERFLOW, ERRNO_ENOSYS, ERRNO_MAX,
        EVENT_ALIGN, EVENT_CODE_OFFSET, EVENT_FLAGS_OFFSET, EVENT_SEQUENCE_OFFSET,
        EVENT_SIZE, EVENT_SOURCE_OFFSET, EVENT_TYPE_OFFSET, EVENT_VALUE_OFFSET,
        FORMAT_BGRA8888, INPUT_FLAG_OVERFLOW, INPUT_MAX_RECORDS, INPUT_OVERFLOW_CODE,
        INPUT_OVERFLOW_TYPE, INPUT_SOURCE_KEYBOARD, INPUT_SOURCE_SYNTHETIC,
        INPUT_SOURCE_TABLET, SYS_DISPLAY_SUBMIT, SYS_INPUT_READ,
    };
}
