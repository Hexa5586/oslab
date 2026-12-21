# 实验十二　从一个像素到一帧画面（选做）

先交一个紫色像素。显示区最少有 16 列、16 行，余下的位置该用什么颜色填？

## 分开看三件事

在本目录执行 `make build` 和 `make judge`，选实验十二。18 个用例会自行送键和检查画面，默认只用终端。想看测试中的画面，可以用 `make judge display=1`，仍由工具按键。

1. 在 [devices.rs](src/devices.rs) 看内核怎样找到设备寄存器。再看 [dma.rs](src/dma.rs) 中的缓冲区。假定从物理地址 `0x86024000` 起借了 4097 个字节。内核用 `0xffffffc006024000` 写第一个字节，设备读最后一个字节时用哪个地址？
2. 在 [display_submit.rs](src/display_submit.rs) 追踪用户交来的一帧。`graphics.frame.minimum` 先交一个像素，再交两幅三色条纹图，一幅宽 3 高 20，另一幅宽 20 高 3。右边和下边各要补几列、几行？只测单个像素，能发现把一整列都补成左上角颜色的错误吗？
3. 在 [input.rs](src/input.rs) 看按下和松开怎样送到用户程序。自动测试中的小程序检测到 A 键就把画面改成红色，松开又变回蓝色。

## 试一次自己的按键

[看过这一阶段的改动](changes.patch)后，如果当前还停在 shell，先输入 `exit` 关机。在 Ubuntu 桌面的终端执行 `make run display=1`。等测试结束，在 `OSLAB_INITIAL_TASK_READY` 后的 `oslab>` 输入 `play move`。点进图形窗口，按四次向右键，让青色方块走到金色格子。也可以中途按 Esc 回到提示符。

回到串口终端，执行 `mgba pokemon.gba --frames 50`，等提示符回来。这里打开的是课程提供的另一份 ROM。再输入 `mgba` 就可以一直运行。在图形窗口里用方向键操作，按 Esc 退出，回终端输入 `exit` 关机。
