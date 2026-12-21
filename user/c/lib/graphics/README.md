# 从 C 程序提交图像和读取按键

实验十二用 [graphics.h](include/oslab/graphics.h) 声明两个函数。[graphics_abi.h](include/oslab/graphics_abi.h) 给出像素格式、事件字段和布局。编译本库和使用它的程序时都要定义 `OSLAB_ENABLE_GRAPHICS_V1`。在本目录可以先生成一个 RV64 目标文件。

```sh
mkdir -p build
riscv64-unknown-elf-gcc -std=c11 -O2 -ffreestanding -fno-builtin \
  -march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany \
  -DOSLAB_ENABLE_GRAPHICS_V1 -Iinclude -c src/graphics.c -o build/graphics.o
```

`oslab_graphics_display_submit` 每次提交一整帧 BGRA8888。宽高都是 64 时，传入的长度是 `64 * 64 * 4`，单位为字节。返回 0 表示内核已完成复制，这时就能改写原数组。显示设备可能稍后才把图画出来。

`oslab_graphics_input_read` 的容量和返回值都以事件条数为单位。一个事件占 16 字节，按 4 字节对齐，字段为小端。最多一次取 16 条。队列为空或第一组放不下时返回 0。

两个函数失败都返回 `-1`。例如交了一帧长度错误的图，内核返回 `-22`，用户程序从 `oslab_graphics_errno` 读到 22。下一次成功不会清除这个值。若内核返回正的提交结果，或声称读出的条数超过容量或上限，本库按 `EINVAL` 报错。
