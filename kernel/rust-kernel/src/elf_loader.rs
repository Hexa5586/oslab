//! 按 ELF 程序头建立私有地址空间、装入各段并准备无参数用户栈。

use crate::abi;
use crate::argv_stack;
use crate::elf_validate::{self, Image, Segment};
use core::ffi::c_void;

const PAGE: usize = 4096;
const STACK_PAGES: usize = abi::USER_STACK_SIZE as usize / PAGE;
const STACK_LOW: usize = argv_stack::STACK_TOP - STACK_PAGES * PAGE;

// 当前映射接口使用课程权限位：R=1、W=2、X=4、U=8。
const STACK_PERMISSIONS: u64 = 1 | 2 | 8;

pub struct LoadedProgram {
    pub space: *mut c_void,
    pub entry: usize,
    pub initial_sp: usize,
    /// 已写进用户栈的参数个数
    pub argc: usize,
}

unsafe impl Send for LoadedProgram {}

impl LoadedProgram {
    /// 任务回收时由内核主动销毁它持有的地址空间。
    pub fn release(self) -> i32 {
        crate::release_task_space(self.space)
    }
}

fn map_segments(
    space: *mut c_void,
    file: &[u8],
    image: &Image,
) -> Result<(), i32> {
    for segment in &image.loads {
        map_segment(space, file, segment)?;
    }
    Ok(())
}

fn map_segment(
    space: *mut c_void,
    file: &[u8],
    segment: &Segment,
) -> Result<(), i32> {
    let mut va = segment.va;

    while va < segment.page_end {
        let within = va - segment.va;
        let copy_len = segment
            .file_size
            .saturating_sub(within)
            .min(PAGE);

        let mut pa = 0u64;
        let rc = crate::oslab_page_alloc(&raw mut pa);
        if rc != 0 {
            return Err(rc);
        }

        let page = crate::kernel_ptr(pa);
        if page.is_null() {
            let _ = crate::oslab_page_free(pa);
            return Err(-22);
        }

        // oslab_page_alloc 已把整页清零，这里只复制文件提供的字节。
        // BSS 部分和段末页的剩余字节因此保持为零。
        if copy_len > 0 {
            let src = unsafe {
                file.as_ptr()
                    .add(segment.offset + within)
            };
            unsafe {
                core::ptr::copy_nonoverlapping(src, page, copy_len);
            }
        }

        // map 成功后物理页归 space 所有；失败时仍归调用者，需要手动归还。
        let rc = crate::oslab_space_map(
            space,
            va as u64,
            pa,
            segment.permissions,
        );
        if rc != 0 {
            let _ = crate::oslab_page_free(pa);
            return Err(rc);
        }

        va += PAGE;
    }

    Ok(())
}

/// 校验并装入 ELF，把 args 排成用户启动参数帧后写入用户栈。
/// 失败时回收本次已建立的全部页和页表。
pub fn load(file: &[u8], args: &[&[u8]]) -> Result<LoadedProgram, i32> {
    let image = elf_validate::parse(file).map_err(|_| -8i32)?;
    let frame = argv_stack::Frame::prepare(args).map_err(|_| -22i32)?;

    let mut space: *mut c_void = core::ptr::null_mut();
    let rc = crate::oslab_space_create(&raw mut space);
    if rc != 0 {
        return Err(rc);
    }

    let result = (|| -> Result<LoadedProgram, i32> {
        map_segments(space, file, &image)?;

        let mut brk_initial = 0usize;
        for segment in &image.loads {
            if segment.page_end > brk_initial {
                brk_initial = segment.page_end;
            }
        }
        if brk_initial == 0 {
            return Err(-8);
        }
        let rc = crate::oslab_space_brk_init(space, brk_initial as u64);
        if rc != 0 {
            return Err(rc);
        }

        // 16 页可读写用户栈，栈下方的保护页保持未映射。
        let rc = crate::oslab_space_map_zeroed_range(
            space,
            STACK_LOW as u64,
            STACK_PAGES as u64,
            STACK_PERMISSIONS,
        );
        if rc != 0 {
            return Err(rc);
        }

        // 把参数个数、指针表和字符串一次性复制到新任务的用户栈。
        let initial_sp = frame.sp;
        let copied = crate::oslab_space_copy_out(
            space,
            initial_sp as u64,
            frame.bytes.as_ptr().cast(),
            frame.bytes.len() as u64,
        );

        if copied != frame.bytes.len() as i64 {
            return Err(if copied < 0 {
                copied as i32
            } else {
                -14
            });
        }

        Ok(LoadedProgram {
            space,
            entry: image.entry,
            initial_sp,
            argc: args.len(),
        })
    })();

    match result {
        Ok(program) => {
            // 之后借出句柄也不能由外部 destroy，只能由任务回收。
            crate::mark_task_space(space);
            Ok(program)
        }
        Err(rc) => {
            // 此时 task_owned 仍为 false，destroy 会回收已映射段、页表和栈页。
            let _ = crate::oslab_space_destroy(space);
            Err(rc)
        }
    }
}