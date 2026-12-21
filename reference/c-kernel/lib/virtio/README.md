# 在 C 内核里接入图形设备

实验十二先画一帧，再试按键。工程的 `make build` 会编译驱动，按需链接。

在内核里实现 [graphics.h](../../include/oslab/graphics.h) 声明的两个函数。`oslab_gpu_mmio()` 返回已映射的显卡寄存器，`oslab_dma_ops()` 提供分配、地址查询、固定、解除固定、归还和短暂停顿的回调。两台设备可以复用这一套回调。

| 想试什么 | 包含哪个头文件 | 从哪里开始 |
| --- | --- | --- |
| 从内核显示一幅图 | `<oslab/graphics.h>` | [启动显示、提交和停止](gpu/README.md) |
| 把页交给设备 | `<oslab/virtio_gpu.h>` | [租约及回调类型](gpu/include/oslab/virtio_gpu.h) |
| 读出一批完整的按键 | `<oslab/input.h>` | [接入键盘](input/README.md) |

若想单独操作队列，仍可使用 [virtio_input.h](input/include/oslab/virtio_input.h) 的原始事件接口。此时需要另接输入设备的回调表，管理缓存同步和每一组事件的边界。
