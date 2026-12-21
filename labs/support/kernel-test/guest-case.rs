//! Bounded U-mode testcase diagnostics through the existing write syscall.
//! A marker is one write; the host still applies the original semantic oracle.
pub fn line(id: &str, variant: &str, suffix: &str) {
    let mut bytes = [0u8; 384];
    let mut length = 0;
    for part in ["\n========== OSLAB TEST CASE ", id,
                 if variant.is_empty() { "" } else { "::" }, variant,
                 suffix, " ==========\n"] {
        for byte in part.bytes() {
            if length == bytes.len() { return; }
            bytes[length] = byte; length += 1;
        }
    }
    unsafe { core::arch::asm!("ecall", inlateout("a0") 1usize => _,
        in("a1") bytes.as_ptr(), in("a2") length, in("a7") 64usize); }
}
pub fn start(id: &str, variant: &str) { line(id, variant, " START"); }
pub fn end(id: &str, variant: &str, status: i32) {
    line(id, variant, if status == 0 { " END RESULT: PASS" } else { " END RESULT: FAIL" });
}
