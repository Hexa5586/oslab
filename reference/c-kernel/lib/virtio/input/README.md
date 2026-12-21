# C 键盘驱动

包含 [oslab/input.h](include/oslab/input.h)。在已映射的输入设备中，逐个调用 `oslab_vinput_has_key(registers, 30)`。只有返回 `true` 的设备支持 A 键。查询无需分配物理页。另一个 18 号设备是指针设备（tablet），实验十二只取键盘的事件。

在文件作用域定义

```c
static struct oslab_input keyboard;
static struct oslab_input_events events;
```

1. 调用 `oslab_input_start(&keyboard, registers, 1)`。第二个参数是已经映射的设备寄存器窗口，1 表示键盘。启动后保留这两个对象的地址。成功时返回 `true`。
2. 调用 `oslab_input_poll(&keyboard, &events)`。一次最多收 32 条原始事件。还没收到 `SYN_REPORT` 的那一组会留在暂存区。
3. 准备 `struct oslab_input_record batch[16]`。调用 `oslab_input_peek(&events, batch, capacity)`，只查看。没有完整更新可交付就返回 0。返回值是记录数。
4. 有记录时先检查用户声明的整段容量可写。只把实际取出的记录复制到用户空间，成功后调用 `oslab_input_commit(&events, n)` 移除这批记录。从查看到交付期间，不能让别处修改事件队列。
5. 确定不再使用键盘时，调用 `oslab_input_stop(&keyboard)`。若返回 `false`，设备可能还在使用那些页。保留实例及分配记录。

## 源码和单独试验

- [input_dma.c](src/input_dma.c) 把键盘的事件队列、状态队列接到 `oslab_dma_ops`，两者各用一页。
- [events.c](src/events.c) 处理按键与同步记录、溢出、查看和移除。
- [virtio_input.c](src/virtio_input.c) 处理设备协商、原始队列和复位。QEMU 可以报告空的同步事件能力位图，仍会送来 `SYN_REPORT`。

在本目录执行 `make all` 可以单独交叉编译三个对象。`make test` 用宿主 C 编译器跑 [事件分组测试](tests/events.c)，不需要启动 QEMU。
