# Rust 显示驱动

在实验十二，先把 `DeviceID=16` 的寄存器映射到内核，实现 `oslab_gpu_mmio` 和 `oslab_dma_ops`。设备可以逐窗口查找，想从设备树取得候选地址也可用 `virtio_mmio_regions`。两种方法都要读寄存器确认。

## 画一帧

[设备库说明](../README.md)给出了引入 `KernelHal` 和 `kernel_session!` 的两行代码。宏放在 crate 根，只用一次。

1. 调用 `gpu_session::oslab_display_start()`。如果它返回 0，这一回由我们负责停止。
2. 调用 `gpu_session::with_display`。闭包里用 `prepare_frame(width, height)` 取得紧凑的 BGRA8888 切片，填满后调用 `present_frame()`。切片和帧号都按逻辑尺寸计算。闭包的 `Err` 里存正错误号。
3. 结束时调用 `gpu_session::oslab_display_stop()`。设备状态和两条队列都确认停止后，驱动才归还 DMA 页。

用户态发来一帧时，先检查宽 1 到 1280、高 1 到 720，长度必须为宽乘高乘 4。整段用户内存均可读后，才能把内容复制到驱动借出的切片中。复制失败就退出闭包，不提交。

驱动第一次准备图像时申请能放下 1280×720 个像素的连续页。提交时从最后一行往前，把紧挨着的行搬到实际行距对应的位置。宽或高不足 16 时，在右边重复最后一列，在下边重复最后一行。随后设置扫描区域，传输像素并等待刷新命令的 fence 响应。

## 设备被占用时

`oslab_gpu_open` 和 `oslab_gpu_close` 供直接操作原始设备的代码使用。原始会话和显示服务独占同一块显卡。重复启动或交叉占用返回 `-16`。显示服务闲置时停止返回 0。如果所有者是原始会话，停止显示返回 `-16`，原始会话保持有效。

显卡等待命令完成时会调用 `poll_yield`。复位等待有上限。若无法确认停止，保留设备仍可能访问的存储。公开场景自行启停显示，进入测试前先结束手动观察用的会话。

## 单独编译和检查

在本目录可分别执行

```sh
cargo build --locked --offline --release --target riscv64imac-unknown-none-elf
cargo test --locked --offline --lib --target "$(rustc -vV | sed -n 's/^host: //p')"
```

第一条为实验机编译库，第二条在宿主机验证会话状态。上游 [virtio-drivers 0.13.0](../vendor/virtio-drivers) 随工程提供。
