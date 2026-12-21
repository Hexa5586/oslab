//! 页分配体验的 S 态接入点。教学函数通过调用者的管理映射访问两张仍由内核持有的页。
// 课程随包提供的试跑入口，按需声明此模块。
include!(concat!(env!("OSLAB_TEACHING_DIR"), "/pages-rust.rs"));
