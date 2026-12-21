// SPDX-License-Identifier: MIT
use crate::{console, lab_api};

const OFFSET: usize = 0xffff_ffbf_8000_0000;

#[repr(C, align(4096))]
struct Table([usize; 512]);

/// 取出下一级启动页表的内核地址，只供 [`map_pool`] 查表使用。
///
/// - `entry`  上一级表的原始表项。低 10 位必须等于 1，右移 10 位取出的物理页号为 `0x83014` 至 `0x83022`，含两端。
///
/// 符合启动布局时返回 `Some(下级页表的内核地址)`，否则返回 `None`。表页由启动代码保留，不能自行释放。
fn boot_table(entry: usize) -> Option<*mut usize> {
    let ppn = entry >> 10;
    if entry & 1023 != 1 || !(0x83014..0x83023).contains(&ppn) {
        return None;
    }
    Some(((ppn << 12) + OFFSET) as *mut usize)
}

/// 给整个页池建立 S 态可读写、不可执行的高地址映射。没有改动低地址别名。
/// 成功返回 0，时机不对返回 -16，映射冲突返回 -17，启动页表异常返回 -22。
///
/// # Safety
/// 在使用原启动根、关闭 SIE 且尚未创建地址空间时调用一次。表的存储由本内核静态保留。
pub unsafe fn map_pool() -> i32 {
    use core::arch::asm;
    unsafe extern "C" {
        static mut __boot_page_tables_start: u8;
    }
    static mut TABLES: [Table; 80] = [const { Table([0; 512]) }; 80];
    let (satp, status): (usize, usize);
    unsafe {
        asm!("csrr {}, satp", "csrr {}, sstatus", out(reg) satp, out(reg) status);
    }
    if status & 2 != 0 || satp != 0x8000_0000_0008_3013 {
        return -16;
    }

    let root = (&raw mut __boot_page_tables_start) as *mut usize;
    let Some(l1) = boot_table(unsafe { root.wrapping_add(256).read_volatile() }) else {
        return -22;
    };
    let tables = (&raw mut TABLES).cast::<usize>();
    // 先检查全部目标项。第一张 L0 开头的 35 项紧邻课程输入，必须原样保留。
    unsafe {
        for i in 0..80 {
            let previous = l1.add(48 + i).read_volatile();
            if previous == 0 {
                continue;
            }
            if i != 0 {
                return -17;
            }
            let Some(old) = boot_table(previous) else { return -17 };
            for j in 35..512 {
                if old.add(j).read_volatile() != 0 {
                    return -17;
                }
            }
            for j in 0..35 {
                tables.add(j).write(old.add(j).read_volatile());
            }
        }

        // 0xc7 = V|R|W|A|D。高半区的 80 张表只覆盖 40925 个新页。
        for n in 35..80 * 512 {
            tables.add(n).write(((0x86000 + n) << 10) | 0xc7);
        }
        asm!("fence rw, rw");
        for i in 0..80 {
            let pa = (tables.add(i * 512) as usize) - OFFSET;
            l1.add(48 + i).write_volatile(((pa >> 12) << 10) | 1);
        }
        asm!("sfence.vma zero, zero");
    }
    0
}

/// 试分配两张页并写入 A 和 B。归还第一页后读回第二页，最后归还第二页。
///
/// - `kernel_ptr`  地址换算函数，接收按 4096 字节对齐的页首物理地址，返回对应的内核可写指针。没有映射时返回空指针。
///
/// 结果输出到串口。未能取得两张不同的页或缺少映射时，不向页内写字节。
///
/// # Safety
/// 先准备页池映射和分配接口。传入有效的函数，确保返回的非空指针在归还相应页之前一直指向该页且可读写。
pub unsafe fn try_pages(kernel_ptr: fn(u64) -> *mut u8) {
    let (mut a, mut b) = (0, 0);
    let rc = unsafe { lab_api::oslab_page_alloc(&mut a) };
    if rc != 0 {
        let _ = console::oslab_println!("第一页分配失败 rc={}", rc);
        return;
    }
    let rc = unsafe { lab_api::oslab_page_alloc(&mut b) };
    if rc != 0 || a == b {
        if rc != 0 {
            let _ = console::oslab_println!("第二页分配失败 rc={}", rc);
        } else {
            let _ = console::oslab_println!("两次分配得到了同一张页");
        }
        unsafe { lab_api::oslab_page_free(a) };
        return;
    }

    let (first, second) = (kernel_ptr(a), kernel_ptr(b));
    let mapped = !first.is_null() && !second.is_null();
    if mapped {
        unsafe {
            first.write_volatile(b'A');
            second.write_volatile(b'B');
            let _ = console::oslab_println!("两页各自读回 {} {}",
                char::from(first.read_volatile()), char::from(second.read_volatile()));
        }
    } else {
        let _ = console::oslab_println!("有一张页找不到管理映射");
    }
    let rc = unsafe { lab_api::oslab_page_free(a) };
    // 第一页已归还，不能再碰 first。
    if rc == 0 && mapped {
        let byte = unsafe { second.read_volatile() };
        let _ = console::oslab_println!("归还第一页后，第二页读回 {}", char::from(byte));
    }
    if rc != 0 {
        let _ = console::oslab_println!("第一页归还失败 rc={}", rc);
    }
    let rc = unsafe { lab_api::oslab_page_free(b) };
    if rc != 0 {
        let _ = console::oslab_println!("第二页归还失败 rc={}", rc);
    }
}
