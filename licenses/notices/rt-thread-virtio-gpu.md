# RT-Thread Virtio-GPU 2D 驱动移植说明

C 学生框架与 C 参考内核的 GPU 驱动使用 RT-Thread 的 2D 命令定义与持久 primary resource 更新流程。固定来源为 [RT-Thread/rt-thread](https://github.com/RT-Thread/rt-thread/tree/338eb83718e2202d151d6fd0488ad0593beddb2a)，提交 `338eb83718e2202d151d6fd0488ad0593beddb2a`：

- [components/drivers/virtio/virtio-gpu.c](https://github.com/RT-Thread/rt-thread/blob/338eb83718e2202d151d6fd0488ad0593beddb2a/components/drivers/virtio/virtio-gpu.c)
- [components/drivers/virtio/virtio_config/virtio-gpu.h](https://github.com/RT-Thread/rt-thread/blob/338eb83718e2202d151d6fd0488ad0593beddb2a/components/drivers/virtio/virtio_config/virtio-gpu.h)

两个上游文件均声明 `Copyright (c) 2006-2023, RT-Thread Development Team`，采用 Apache-2.0 许可。完整许可与本地移植声明随两份独立工程分发：

| 工程 | 许可原文 | 版权与修改说明 |
| --- | --- | --- |
| C 学生框架 | [LICENSE](../../kernel/c-kernel/lib/virtio/gpu/LICENSE) | [NOTICE](../../kernel/c-kernel/lib/virtio/gpu/NOTICE) |
| C 参考内核 | [LICENSE](../../reference/c-kernel/lib/virtio/gpu/LICENSE) | [NOTICE](../../reference/c-kernel/lib/virtio/gpu/NOTICE) |

本地移植保留课程自己的 DMA 租约 HAL、Virtio-MMIO split-ring 传输、响应与 fence 检查，使用课程接口替代 RT-Thread 的设备、工作队列、completion 和 framebuffer 接口。公开的 `oslab_vgpu_*` 调用方式保持不变；同尺寸帧复用显示资源，尺寸变化时先准备新资源再切换。实际修改在本地源文件与各工程 `NOTICE` 中标明。
