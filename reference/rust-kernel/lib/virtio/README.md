# 在 Rust 内核里接入图形设备

实验十二用到 [GPU](gpu/README.md)、[键盘](input/README.md) 和本地 [virtio-drivers](vendor/virtio-drivers) 依赖。工程已经配好 Cargo。

先写 `oslab_gpu_mmio` 和 `oslab_dma_ops`。前者返回显卡寄存器的内核地址，后者提供一套可以向物理页池申请连续内存的回调。类型在 [lab_api.rs](../lab_api.rs)。

在学生工程的 `src/main.rs` 加入

```rust
#[path = "../lib/virtio/kernel_hal.rs"]
mod graphics_hal;
oslab_virtio_gpu::kernel_session!(gpu_session, crate::graphics_hal::KernelHal);
```

[KernelHal](kernel_hal.rs) 把两种驱动都接到刚才的回调表。先画一帧，再接键盘。想自己处理设备共享缓冲区，也可以实现 `virtio_drivers::Hal` 和 `oslab_virtio_gpu::PollPlatform`，替换宏里的类型。

## 为什么要提前留一页

上游队列要反复把命令、响应和键盘事件交给设备。它的 `share` 函数只能返回物理地址。要是临时申请失败，函数没有地方报告“内存不足”。

所以 `KernelHal` 第一次分配队列时就从普通页池多申请一页。前 1024 字节切成 64 个小槽，余下 3072 字节切成 6 个大槽。每次请求只借其中一段，等驱动确认设备完成再归还。最后一个队列或帧缓冲区释放、所有借用都结束后，再把这张页也还回去。帧像素单独占连续页。

这套大小只适用于课程平台的单核、轮询和现有驱动。一次回调返回之前，不能再次进入设备库。`yield_now` 可以短暂停顿。
