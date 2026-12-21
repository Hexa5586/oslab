# mGBA 的来源和分发范围

课程使用 mGBA 0.10.5，取自提交 `26b7884bc25a5933960f3cdcd98bac1ae14d42e2`。[upstream/](upstream/) 保留了这个版本的源文件子集和原始 README。[sources.txt](sources.txt) 逐项列出交给 C 编译器的上游源码。移植用到的 `blip_buf` 由 [Makefile](Makefile) 另行编译。

| 内容 | 随附的许可或授权 |
| --- | --- |
| mGBA | MPL-2.0，见 [upstream/LICENSE](upstream/LICENSE) |
| `upstream/src/third-party/blip_buf` | LGPL-2.1，见 [blip_buf.txt](upstream/res/licenses/blip_buf.txt) |
| 课程移植代码 | 各文件开头的 SPDX 声明 |
| [自动测试 ROM](../../labs/lab12-graphics/rom/README.md) | 课程原创，按仓库的 MIT 许可分发 |
| `assets/pokemon-phantom.gba.xz` 及其解压后装入 MiniFS 的 `pokemon.gba` | 课程所有者已确认课程分发授权。此授权独立于上述软件许可。 |

分发时请保留 mGBA、`blip_buf` 的源代码、声明和许可原文。修改上游代码时注明改动。授权游戏 ROM 沿用课程输入的授权范围，不得改标为 MIT、MPL 或 LGPL。课程没有随附外部专有 BIOS。

## 移植范围

这里用自己的 Makefile 交叉编译 RV64 用户程序。它通过课程系统调用访问 MiniFS，把读入的 ROM 包装成内存中的 `VFile`，通过图形和输入库提交画面、读取按键。手动运行和自动测试都从这份应用源码编译。测试版另链接 [frame_result.c](../../labs/lab12-graphics/mgba/frame_result.c)，每次提交画面后记录返回值并让出处理器，方便在下一帧覆盖屏幕前取样。

构建不经过上游 CMake，也不编译桌面、音频和线程前端。最终链接会检查未解析的符号。实际显示、按键和存档要在运行中检查，步骤见 [README.md](README.md)。
