# 在自己的内核里运行 mGBA

完成实验十二后，按指导书最后一节启动显示、挂载 MiniFS 并进入 shell。先在串口终端敲一行

```text
mgba pokemon.gba --frames 50
```

图形窗口显示 50 帧后，串口应该重新出现 `oslab> `。程序每帧都要读一次键盘，即使我们没按键，内核也要能在没有事件时立即返回。想多看一会儿，输入 `mgba`。省略文件名时，打开的也是 `pokemon.gba`。

点一下图形窗口再按键。串口终端里的按键传不到游戏里。

| 键盘 | 掌机上的键 |
| --- | --- |
| 方向键 | 十字键 |
| A 或 Z、B 或 X | A、B |
| Enter、Backspace | Start、Select |
| Q、E | L、R |

按 Esc 可以回到 shell。想接着玩，先在游戏里保存进度，再按 Esc。等串口报告 Flash 已写回 MiniFS，在同一次开机中输入 `mgba` 就可以读档。退出 QEMU 再开机，用的又是最初的镜像。

## 这里用到了哪些内核功能

打开 [mgba_user.c](src/mgba_user.c)，从 `main` 开始看。

1. `load_rom` 调用 `oslab_sbrk` 申请 32 MiB **用户堆**，再用 `file_read` 把整个文件读到这里。课程 ROM 有 33,554,188 字节。剩下 244 字节预填了 `0xff`，交给模拟器的长度刚好是 2 的幂。这样上游代码就不必再复制整份 ROM。内核的 16 MiB 固定堆装不下这份文件。
2. `mgba_core_init` 在 ROM 里找 `FLASH1M_V` 和 `SIIRTC_V`。前者对应 128 KiB Flash，后者表示卡带有时钟。课程程序每次从 2026 年 1 月 1 日零时（UTC）起算，按模拟帧数推进。计时和应用自己的 16 MiB 静态数组 `arena` 都在 [freestanding_runtime.c](src/freestanding_runtime.c) 里。
3. 每画一帧，程序先读按下、松开事件，再把画面转成 240 × 160 的 BGRA8888 像素，调用 `display_submit`。按下后一直走个不停，可以先用 `play move` 和指导书里的按键打印程序检查松键事件。
4. 打开 `pokemon.gba` 时，读档用的是 `pokemon.sav`。镜像里预留了这个文件，最初的 128 KiB 全是 `0xff`。模拟器和存档文件之间的读写经过内存里的 `VFile`。正常退出时，程序把 Flash 写回原文件。如果打开时读不到对应的 `.sav`，串口会提示这次进度无法保留。

自动测试另挂一份小镜像，里面放的是[课程原创 ROM](../../labs/lab12-graphics/rom/README.md)。测试运行 `mgba course-test.gba --frames 50`，检查按键前后画面怎样从蓝色变成红色、再回到蓝色。平常进 shell 用的镜像里没有这份测试文件。

## 修改用户程序

课程包里已有编译好的用户 ELF。在仓库根目录执行下面的命令，可以单独编译修改后的应用。

```sh
make -C user/mgba all
```

默认生成 `user/mgba/build/mgba.elf`。这一步只编译应用，现有的 MiniFS 镜像仍装着原来的程序。要让内核读到修改后的程序，在完整源码仓库根目录运行 `make assets`，再到内核工程里重新构建、启动。

`BUILD_DIR` 可指定输出目录，`TEXT_ORIGIN` 可改文本段基址（默认 `0x200000`）。编译用到 [sources.txt](sources.txt) 列出的上游文件、本目录的移植代码，以及 [user/c](../c/README.md) 的启动和系统调用库。版本、授权和随附许可见 [UPSTREAM.md](UPSTREAM.md)。
