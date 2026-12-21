# 一帧里只改一个参数

从一块可读的蓝色缓冲区开始。正常参数是宽 64、高 64、格式 1、长度 16384 字节。前七项分别给出一种不合法的格式、长度或尺寸，C 用户库应返回 `-1`，错误号为 22。最后一项先交一帧，再试三种地址并核对屏幕。

整组调用 `oslab_judge_lab_12_group_frame_boundaries_testcase()`。

## `graphics.frame.invalid-format · FRAME-05`　格式无效

宽、高和长度不变，只把格式改成 2。

- `oslab_judge_lab_12_case_graphics_frame_invalid_format_testcase()`

## `graphics.frame.short-length · FRAME-06`　少一个字节

传入长度 16383。不能补齐以后接受。

- `oslab_judge_lab_12_case_graphics_frame_short_length_testcase()`

## `graphics.frame.long-length · FRAME-07`　多一个字节

传入长度 16385。应先拒绝这个长度，不能读取多余的字节。

- `oslab_judge_lab_12_case_graphics_frame_long_length_testcase()`

## `graphics.frame.zero-width · FRAME-08`　宽度为零

宽 0、高 1，长度 0，指针仍然有效。不能把它解释成清屏。

- `oslab_judge_lab_12_case_graphics_frame_zero_width_testcase()`

## `graphics.frame.zero-height · FRAME-09`　高度为零

宽 1、高 0，长度 0。即使乘积正好也是零，高度仍不合法。

- `oslab_judge_lab_12_case_graphics_frame_zero_height_testcase()`

## `graphics.frame.width-over-max · FRAME-10`　比允许的宽度多一列

宽 1281、高 1，长度 5124。字节数与尺寸完全相符，只有宽度越界。

- `oslab_judge_lab_12_case_graphics_frame_width_over_max_testcase()`

## `graphics.frame.height-over-max · FRAME-11`　比允许的高度多一行

宽 1、高 721，长度 2884。只有高度越界。

- `oslab_judge_lab_12_case_graphics_frame_height_over_max_testcase()`

## `graphics.frame.unmapped-range · FRAME-12`　地址出错后原来的画面还在吗

先成功提交 64 乘 64 的蓝色画面。再从 `0x3fffff0000` 提交一个像素，四字节都在保护区。从这个地址前四字节提交相邻两个像素，只有后一个落在保护区。两次都应报错 14。最后从 `UINT64_MAX - 3` 提交一个像素，地址加 4 溢出，报错 75。三次调用都返回 `-1`，截屏仍应全蓝。

- `oslab_judge_lab_12_case_graphics_frame_unmapped_range_testcase()`
