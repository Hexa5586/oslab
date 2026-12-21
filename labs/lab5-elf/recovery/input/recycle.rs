#![no_std]
include!(env!("OSLAB_RECYCLE_LAYOUT_RS"));
// Rust课程实现用正常allocator取回指定已回收页；不依赖分配器搜索次序。
// 其他临时取得的页全部归还，返回的页独占属于调用者，随后转交B空间。
unsafe extern "C" {
    fn oslab_page_alloc(out: *mut u64) -> i32;
    fn oslab_page_free(pa: u64) -> i32;
    fn oslab_heap_alloc(bytes: usize, alignment: usize) -> *mut core::ffi::c_void;
    fn oslab_heap_free(pointer: *mut core::ffi::c_void);
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_elf_course_recycle_rust(target: u64, out: *mut u64) -> i32 {
    let temporary = unsafe { oslab_heap_alloc(INVENTORY_PAGES * core::mem::size_of::<u64>(), 16) }.cast::<u64>();
    if temporary.is_null() {
        return -12;
    }
    let mut count = 0;
    let mut result = -12;
    let mut selected = 0;
    while count < INVENTORY_PAGES {
        let mut pa = 0;
        let rc = unsafe { oslab_page_alloc(&mut pa) };
        if rc != 0 {
            result = rc;
            break;
        }
        if pa == target {
            selected = pa;
            result = 0;
            break;
        }
        unsafe {
            temporary.add(count).write(pa);
        }
        count += 1;
    }
    while count > 0 {
        count -= 1;
        let pa = unsafe { temporary.add(count).read() };
        let rc = unsafe { oslab_page_free(pa) };
        if rc != 0 {
            result = rc;
        }
    }
    unsafe {
        oslab_heap_free(temporary.cast());
    }
    if result == 0 {
        unsafe { out.write(selected) };
    } else if selected != 0 {
        let _ = unsafe { oslab_page_free(selected) };
    }
    result
}
