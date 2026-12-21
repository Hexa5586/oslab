# 屏幕上的颜色与键盘上的 A

显示用例在设备完成呈现后逐像素比较，按实际行距读取。键盘用例从用户态调用 `input_read`。除专门试错外，标志取 0。每项运行结束后回收任务和所占页。

整组调用 `oslab_judge_lab_12_group_graphics_workloads_testcase()`。

## `graphics.frame.solid-copy · FRAME-01`　已经提交的帧不会跟着用户缓冲区变色

提交 64 行 64 列、16384 字节的蓝帧，每像素四字节依次是 255、0、0、255。成功后立即改成 0、0、255、255。显示尺寸仍为 64 乘 64，4096 个像素都应为蓝色。

- `oslab_judge_lab_12_case_graphics_frame_solid_copy_testcase()`

## `graphics.frame.checkerboard · FRAME-02`　每隔八个像素换色

提交宽高各 64 的黑白棋盘格。每格宽高各 8，左上角是黑色。逐个核对像素，特别是颜色切换处和画面的四边。

- `oslab_judge_lab_12_case_graphics_frame_checkerboard_testcase()`

## `graphics.frame.minimum · FRAME-03`　先交一个像素，再换两种尺寸

三次提交都应成功。先交一个紫色像素，显示区扩展到 16 乘 16，所有像素 RGB 均为 `(128,0,128)`。接着交宽 3 高 20 的窄图，三列依次蓝、绿、红。显示 16 列，右边新增的 13 列全红。最后交宽 20 高 3 的扁图，三行依次蓝、绿、红。显示 16 行，下面新增的 13 行全红。每幅图都逐像素核对。

- `oslab_judge_lab_12_case_graphics_frame_minimum_testcase()`

## `graphics.frame.maximum-border · FRAME-04`　把四条边画成四种颜色

提交 1280 列、720 行，共 3686400 字节。上红下蓝、左绿右白，角点按上下边取色，内部 RGB 为 `(16,32,48)`。核对实际尺寸和每一个像素。

- `oslab_judge_lab_12_case_graphics_frame_maximum_border_testcase()`

## `graphics.input.empty · INPUT-01`　空读不能拖住同伴

队列为空，容量 16，即便给出保护区地址也应返回 0。容量改成 0 或 17，或标志为 1，报错 22。容量为 `UINT64_C(1) << 60`，乘 16 溢出，报错 75。再用填满 `0xa5` 的 256 字节缓冲区和正常参数反复读取。另一个任务睡眠 32 次，每次 1 毫秒。它完成时，读者已经调用过读取，每次都返回 0，整个缓冲区不变。通知读者结束，两任务都应正常退出 0。

- `oslab_judge_lab_12_case_graphics_input_empty_testcase()`

## `graphics.input.keyboard-a-press-release · INPUT-02`　换个地址，还能读回原来的按键吗

按下并松开 A。从数据段末尾前 128 字节开始写，下一页没有映射。容量填 16，报错 14，前 128 字节不变。把地址改为 `UINT64_MAX - 15`，报错 75。两次错误都保留原队列。换成正确地址，容量 1 返回 0，容量 3 返回按下和 SYN，容量 16 读回释放和 SYN。两次按键的类型为 1、代码为 30，值依次为 1、0。SYN 的类型、代码和值都为 0。四条记录的来源为 1，标志为 0，序号依次加一，允许 32 位回绕。

- `oslab_judge_lab_12_case_graphics_input_keyboard_a_press_release_testcase()`

## `graphics.input.overflow-recover · INPUT-03`　队列装不下以后再按一次

先分四批按下并松开 A，每批四次。每次只给一条容量，读取应一直返回 0。队列里已有 64 条。第 17 次按下时暂不松开，这次应读出一条标记，类型 65535、代码 1、来源 0、标志 1，丢弃数为 66。现在松开 A，再按下并松开一次。应读回松开、按下、松开三组，共六条记录，从标记的下一个序号开始连续编号。

- `oslab_judge_lab_12_case_graphics_input_overflow_recover_testcase()`
