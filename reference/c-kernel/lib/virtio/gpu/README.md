# C 显示驱动

## 画一帧

内核实现 `oslab_gpu_mmio()` 和 `oslab_dma_ops()`。前者借出寄存器窗口的内核指针，后者借出回调表和上下文。队列、命令和帧缓冲都向这张表申请普通物理页。回调类型见 [virtio_gpu.h](include/oslab/virtio_gpu.h)。

1. 调用 [graphics.h](../../../include/oslab/graphics.h) 中的 `oslab_display_start()`。成功返回 0。
2. 调用 `oslab_display_present(pixels, bytes, width, height)`。`pixels` 必须指向内核自己的副本。宽 1 到 1280，高 1 到 720，`bytes` 恰好等于宽乘高乘 4。每行紧接上一行，像素四个字节依次为 B、G、R、A。
3. 等待显示服务返回。成功为 0，参数不对为 `-22`，内存不足为 `-12`，尚未启动或设备出错为 `-5`。函数返回后就可以复用自己的数组。
4. 只要启动成功，用完都要调用 `oslab_display_stop()`。若返回 `-5`，保留设备仍可能访问的页。

## 再画一帧

宽或高不足 16 时，驱动在右侧重复最后一列、在下方重复最后一行。提交两个大小不同的逻辑帧，实际显示尺寸有可能相同。

| 什么时候 | 驱动在做什么 |
| --- | --- |
| 第一次显示 | 申请连续页，建立图像资源，上传后让屏幕显示这一幅图。 |
| 实际显示尺寸没变 | 覆写已持有的页，再次传输和刷新。 |
| 实际显示尺寸改变 | 在新页中先准备新图像。切换显示成功后才归还旧资源。分配失败保留原画面。 |
| 关闭显示 | 复位设备，确认 `Status` 和两条队列的 `QueueReady` 都为 0，再归还页。 |

驱动等待命令完成时调用 `yield`，等到相应的 fence 响应再使用结果。轮询次数不能证明设备已经写完。复位读回有上限，未能确认时保留页。

## 设备被占用时

直接操作原始驱动用 `oslab_gpu_open` 和 `oslab_gpu_close`。同一时刻，原始会话和显示服务只能用一个。重复启动或交叉占用返回 `-16`。原始会话占用时，停止显示返回 `-16`，原始会话保持有效。

## 来源与单独编译

本库将 [RT-Thread 的 Virtio-GPU 2D 驱动](https://github.com/RT-Thread/rt-thread/blob/338eb83718e2202d151d6fd0488ad0593beddb2a/components/drivers/virtio/virtio-gpu.c)的命令与持久显示资源流程移植到课程框架，提供 Virtio-MMIO v2、BGRA8888 全帧提交接口。固定上游提交为 `338eb83718e2202d151d6fd0488ad0593beddb2a`。版权、修改范围及 Apache-2.0 许可见本目录的 [NOTICE](NOTICE) 和 [LICENSE](LICENSE)。

在本目录执行 `make all` 可以单独交叉编译驱动。执行 `python3 tests/run.py` 可以用宿主编译器检查会话状态。这个自测用替身模拟设备，实际像素仍需到 QEMU 中看。
