# 用一段有限的程序串起显示和输入

准备用户堆、文件读取和带参数任务。用例自行挂载 `mgba-course.img`，其中有课程原创的 `course-test.gba`。

整组调用 `oslab_judge_lab_12_group_mgba_testcase()`。`make judge` 默认在后台取帧。需要看画面时用 `make judge display=1`，按键仍由工具发送。

## `graphics.mgba.rom-load-display-input · MGBA-01`　第 16、32 和 48 帧分别是什么颜色

用四个参数 `mgba`、`course-test.gba`、`--frames`、`50` 启动程序。第 16 帧捕获蓝色，按住 A。第 32 帧捕获红色，再释放 A。第 48 帧应恢复蓝色。每帧宽 240、高 160，BGRA8888 格式共 153600 字节，透明度字节为 255。三次提交均返回 0，按键和捕获均已确认，每张图的 38400 个像素全部匹配。运行到第 50 帧，回收任务、停止显示、卸载镜像并核对页数。

- `oslab_judge_lab_12_case_graphics_mgba_rom_load_display_input_testcase()`
