# 为什么按下 A，屏幕就变红了

实验十二的自动测试在 mGBA 里运行 [course-test.S](course-test.S)。这段 ARM7TDMI 汇编一遍遍读取掌机的 `KEYINPUT` 寄存器。最低位为 0 时，A 键按下，程序把 240 × 160 个像素都写成红色。松开后这一位变回 1，下一遍就写蓝色。程序用的是 GBA 的 mode 3，像素是 RGB555。用户程序提交给内核的画面已经由 mGBA 和移植代码转换成 BGRA8888。

小程序一直循环，外面的 mGBA 运行到第 50 帧就退出。测试在按键前、按住时、松开后各取一帧。这样既能看出输入有没有送到用户程序，也能看出画面有没有送到显示设备。这里没有音频和存档，也没有帧率要求。

## 单独重编译

课程包里已带有 `course-test.gba`。修改汇编后，可在本目录用 Clang 的 ARM 汇编器和 `llvm-objcopy` 重建，再和随包的文件比较。

```sh
make all
cmp build/course-test.gba ../graphics-workloads/artifacts/rom/course-test.gba
```

比较相同时，`cmp` 没有输出。默认生成 `build/course-test.o` 和 `build/course-test.gba`，不会覆盖课程包里的文件。`make clean` 只删除这两个产物。`BUILD_DIR` 指定输出目录，`CLANG`、`OBJCOPY` 指定工具。

## 两份 ROM 的来源

`course-test.gba` 是课程原创，按仓库的 [MIT 许可](../../../LICENSE) 分发。它开头有一条分支指令，头部其余位置填零，mGBA 0.10.5 能识别这种未补全的头部。文件仅供模拟器使用，不含 Nintendo 标志、外部 BIOS、第三方游戏或图像数据。

在平常的 shell 里输入 `mgba` 打开的是另一份 ROM。课程将 [授权输入](../../../user/mgba/UPSTREAM.md) 解压后以 `pokemon.gba` 的名字放入 MiniFS。该文件有单独的课程分发授权，本目录的 MIT 许可不适用于它。
