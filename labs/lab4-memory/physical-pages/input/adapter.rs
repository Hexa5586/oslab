#![no_std]
//! 从 Rust 逐页申请和归还。记录地址、查重和计数都在本侧完成。
include!(env!("OSLAB_PHYS_INPUT_LAYOUT_RS"));

unsafe extern "C" {
    fn oslab_page_alloc(pa: *mut u64) -> i32;
    fn oslab_page_free(pa: u64) -> i32;
    fn oslab_judge_text(text: *const u8);
    fn oslab_judge_fact(field: *const u8, value: u64);
    fn oslab_phys_cycle_begin(index: u32, variant: *const u8);
    fn oslab_phys_invalid_free(unaligned: i32, reserved: i32, twice: i32);
    fn oslab_phys_cycle_finish(
        n: u32,
        clean: u32,
        restore: u32,
        restored_free: u32,
        restored_terminal: i32,
        unique: u32,
        valid: u32,
        last: i32,
        output: u64,
        reuse: u32,
    );
}

// 普通页池还没供其他人使用。单核关中断运行本组，两个数组均放在内核 BSS。
static mut HELD: [u64; INVENTORY_PAGES] = [0; INVENTORY_PAGES];
static mut LIVE: [bool; INVENTORY_PAGES] = [false; INVENTORY_PAGES];

fn slot(pa: u64) -> Option<usize> {
    if (START..END).contains(&pa) && pa & 4095 == 0 {
        Some(((pa - START) / 4096) as usize)
    } else {
        None
    }
}

// 只留一张空闲页，分配器无论使用什么策略都该选中它。
unsafe fn reuse_one(held: &mut [u64; INVENTORY_PAGES]) -> bool {
    let middle = &mut held[held.len() / 2];
    let chosen = *middle;
    if unsafe { oslab_page_free(chosen) } != 0 {
        return false;
    }
    *middle = 0;
    let mut pa = 0;
    if unsafe { oslab_page_alloc(&raw mut pa) } != 0 || pa != chosen {
        return false;
    }
    *middle = pa;
    unsafe { oslab_page_alloc(&raw mut pa) == -12 }
}

/// # Safety
/// 调用期间独占两张记录表，index 取 0 到 3。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_phys_case_run_rust(index: u32) {
    unsafe { oslab_phys_cycle_begin(index, c"Rust".as_ptr().cast()) };
    let held = unsafe { &mut *(&raw mut HELD) };
    let live = unsafe { &mut *(&raw mut LIVE) };
    live.fill(false);
    let (mut n, mut clean, mut restore, mut restored_free) = (0, 0, 0, 0);
    let (mut unique, mut valid) = (true, true);
    let (mut last, mut output);
    loop {
        output = 123;
        last = unsafe { oslab_page_alloc(&raw mut output) };
        if last != 0 {
            break;
        }
        let Some(i) = slot(output) else {
            valid = false;
            break;
        };
        if live[i] || n == INVENTORY_PAGES {
            unique = false;
            break;
        }
        live[i] = true;
        held[n] = output;
        n += 1;
    }
    let full = last == -12 && n == INVENTORY_PAGES;
    let reuse = index == 2 && full && unsafe { reuse_one(held) };

    let invalid = if index == 3 && n > 0 {
        let unaligned = unsafe { oslab_page_free(held[0] + 1) };
        let reserved = unsafe { oslab_page_free(START - 4096) };
        Some((unaligned, reserved))
    } else {
        None
    };
    for (i, &pa) in held.iter().take(n).enumerate() {
        if pa == 0 {
            continue;
        }
        if unsafe { oslab_page_free(pa) } == 0 {
            clean += 1;
            if i == 0 {
                if let Some((unaligned, reserved)) = invalid {
                    unsafe { oslab_phys_invalid_free(unaligned, reserved, oslab_page_free(pa)) };
                }
            }
        } else {
            unsafe { oslab_judge_fact(c"physical.cleanup_error".as_ptr().cast(), pa) };
        }
    }

    unsafe {
        oslab_judge_text(
            c"[物理页] 再分配一轮，检查归还后还有多少页可用。\n"
                .as_ptr()
                .cast(),
        )
    };
    live.fill(false);
    let mut terminal;
    loop {
        let mut pa = 0;
        terminal = unsafe { oslab_page_alloc(&raw mut pa) };
        if terminal != 0 {
            break;
        }
        let Some(i) = slot(pa) else { break };
        if live[i] || restore == INVENTORY_PAGES {
            break;
        }
        live[i] = true;
        held[restore] = pa;
        restore += 1;
    }
    for &pa in held.iter().take(restore) {
        if unsafe { oslab_page_free(pa) } == 0 {
            restored_free += 1;
        }
    }
    unsafe {
        oslab_phys_cycle_finish(
            n as u32,
            clean,
            restore as u32,
            restored_free,
            terminal,
            unique as u32,
            valid as u32,
            last,
            output,
            reuse as u32,
        );
    }
}
