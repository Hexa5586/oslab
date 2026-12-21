// 实验十二的按键事件按小端序存放。
#![allow(dead_code)]
pub const EXTENSION_NAMESPACE: &str = "oslab.ext.graphics";
pub const EXTENSION_VERSION: &str = "1.0.0";
pub const EXTENSION_EPOCH: u64 = 1;
pub const EXTENSION_REVISION: u64 = 0;
pub const SYS_DISPLAY_SUBMIT: u64 = 1033;
pub const SYS_INPUT_READ: u64 = 1034;
pub const FORMAT_BGRA8888: u64 = 1;
pub const DISPLAY_WIDTH_MIN: u64 = 1;
pub const DISPLAY_WIDTH_MAX: u64 = 1280;
pub const DISPLAY_HEIGHT_MIN: u64 = 1;
pub const DISPLAY_HEIGHT_MAX: u64 = 720;
pub const BYTES_PER_PIXEL: u64 = 4;
pub const EVENT_SIZE: u64 = 16;
pub const EVENT_ALIGN: u64 = 4;
pub const INPUT_MAX_RECORDS: u64 = 16;
pub const INPUT_SOURCE_SYNTHETIC: u64 = 0;
pub const INPUT_SOURCE_KEYBOARD: u64 = 1;
pub const INPUT_SOURCE_TABLET: u64 = 2;
pub const INPUT_FLAG_OVERFLOW: u64 = 1;
pub const INPUT_OVERFLOW_TYPE: u64 = 65535;
pub const INPUT_OVERFLOW_CODE: u64 = 1;
pub const ERRNO_EINVAL: u64 = 22;
pub const ERRNO_EFAULT: u64 = 14;
pub const ERRNO_ENOSYS: u64 = 38;
pub const ERRNO_EOVERFLOW: u64 = 75;
pub const ERRNO_MAX: u64 = 4095;
pub const EVENT_TYPE_OFFSET: u64 = 0;
pub const EVENT_CODE_OFFSET: u64 = 2;
pub const EVENT_VALUE_OFFSET: u64 = 4;
pub const EVENT_SOURCE_OFFSET: u64 = 8;
pub const EVENT_FLAGS_OFFSET: u64 = 10;
pub const EVENT_SEQUENCE_OFFSET: u64 = 12;

/// 一条输入事件。字段布局由后面的编译期断言检查。
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct GraphicsEvent {
    pub event_type: u16,
    pub code: u16,
    pub value: i32,
    pub source: u16,
    pub flags: u16,
    pub sequence: u32,
}
const _: [(); 16] = [(); core::mem::size_of::<GraphicsEvent>()];
const _: [(); 4] = [(); core::mem::align_of::<GraphicsEvent>()];
const _: [(); 0] = [(); core::mem::offset_of!(GraphicsEvent, event_type)];
const _: [(); 2] = [(); core::mem::offset_of!(GraphicsEvent, code)];
const _: [(); 4] = [(); core::mem::offset_of!(GraphicsEvent, value)];
const _: [(); 8] = [(); core::mem::offset_of!(GraphicsEvent, source)];
const _: [(); 10] = [(); core::mem::offset_of!(GraphicsEvent, flags)];
const _: [(); 12] = [(); core::mem::offset_of!(GraphicsEvent, sequence)];
