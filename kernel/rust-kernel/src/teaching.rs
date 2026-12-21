//! 普通用户程序体验的 S 态接入点。构建器给出教学源码目录，在本模块中编译同一份任务和队列示例。
// 课程随包提供的试跑入口，按需声明此模块。
include!(concat!(env!("OSLAB_TEACHING_DIR"), "/kernel-rust.rs"));
