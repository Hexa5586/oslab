//! Original controlled fragment: only normal SDK write and non-returning exit.
#![no_std]
unsafe extern "C" { fn oslab_rust_sys_write(fd:i32,buffer:*const u8,count:u64)->i64;
  fn oslab_rust_sys_exit(status:i32)->!; }
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_rust_trap_syscall_user()->! {
  static MESSAGE:&[u8]=b"trap: rust write reached\n";
  let written=unsafe { oslab_rust_sys_write(1,MESSAGE.as_ptr(),MESSAGE.len() as u64) };
  unsafe { oslab_rust_sys_exit(if written==MESSAGE.len() as i64 {0} else {1}) }
}
