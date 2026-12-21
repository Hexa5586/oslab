// 只属于课程U程序的数据页；由普通map/copy接口准备和读回，不是内核监控ABI。
const RESULT: *mut i64 = 0x0600_0000 as *mut i64;
pub fn begin() {
    unsafe {
        RESULT.write_volatile(0x4c414238);
    }
}
pub fn fact(value: i64) {
    unsafe {
        let count = RESULT.add(2).read_volatile();
        if (0..64).contains(&count) {
            RESULT.add(3 + count as usize).write_volatile(value);
            RESULT.add(2).write_volatile(count + 1);
        }
    }
}
pub fn complete() {
    unsafe {
        RESULT.add(1).write_volatile(1);
    }
}
