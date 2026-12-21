# 实验十二　从一张蓝帧到一次松键

`oslab_judge_lab_12_case_graphics_frame_solid_copy_testcase()` 提交蓝帧，返回后马上把用户数组涂红。截屏仍应全蓝。若画面也跟着变了，看看设备使用的内存是否还指向用户页。

接着试试另外三项图像用例。

- 棋盘格左上角是黑色，每 8 个像素换色。如果第一行正确、第二行开始错位，比较有效像素占的字节数和实际行距。
- `graphics.frame.minimum` 先交一个紫色像素，再换成 3 列 20 行的竖条和 20 列 3 行的横条。两次增加的 13 列或 13 行都应当是红色。若只能看到蓝色，检查补边时复制的是哪一列或哪一行。
- 1280 列、720 行的图像恰好达到上限。上边红、下边蓝，左绿右白，四个角都取所在行的颜色。

键盘部分有三项，可以分别试。

| 入口 | 关键现象 |
| --- | --- |
| `oslab_judge_lab_12_case_graphics_input_empty_testcase()` | 空队列立即返回 0，缓冲区不动，同伴仍能做完 32 次睡眠 |
| `oslab_judge_lab_12_case_graphics_input_keyboard_a_press_release_testcase()` | 按下和松开 A 各带一个 SYN。容量为 1 不拆组，容量为 3 先取走两条 |
| `oslab_judge_lab_12_case_graphics_input_overflow_recover_testcase()` | 64 条记录后再来一组，先报告丢弃 66 条，再收取后续三组 |

显示和输入一起跑用 `oslab_judge_lab_12_group_graphics_workloads_testcase()`。要核对每条事件的字段和顺序，见[任务书的实验十二](../../../docs/lab-requirements.pdf)。
