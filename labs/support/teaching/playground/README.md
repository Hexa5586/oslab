# 在自己的内核里玩一会儿

看到 `oslab>` 后，可以让自己的内核帮你计时、收一份口算答卷，或者替你留张便签。选做实验接通图形与键盘后，还能在 QEMU 窗口里移动一个小方块。这里的程序供自由体验，玩法由你选。

## 把 play 放进本次运行的 MiniFS

如果运行的是实验十一、实验十二或完整的参考内核，等测试结束，看到提示符就能输入 `play`。这几个版本在启动交互用的 shell 前已经做了下面的安装。

在自己的内核里做到实验十一，先确认你能在自己的 shell 里执行 `cat`。保留实验五接入的教学辅助文件。在内核入口**成功挂载课程镜像之后、启动 shell 之前**加入下面的调用。C 和 Rust 任选自己的语言。

```c
int32_t installed = teaching_run("install-play");
oslab_printf("play 安装结果 = %d\n", installed);
```

```rust
let installed = unsafe { teaching::run("install-play") };
let _ = console::oslab_println!("play 安装结果 = {:?}", installed);
```

在工程目录运行 `make build`、`make run`。要玩实验十二的 `play move`，第二条命令用 `make run display=1`。看到“已装入 play”就可以进 shell 玩了。安装程序会把课程预编译的 ELF 写进一个普通空槽。遇到已有的同名文件会保留它。想在下一次启动也玩，可以把这行调用留在启动路径上。关闭 QEMU 后，便签和本次对镜像的修改都会随之消失。

## 选个玩法

| 在 `oslab>` 后输入 | 接下来做什么 |
| --- | --- |
| `play` | 看中文菜单，回到提示符后挑一个命令。 |
| `play count 5` | 看串口每秒报一个数，直到“时间到！”。可以换成 1 到 9 之间的数。 |
| `play quiz` | 在串口输入答案后按回车。可以退格改答案，或输入 `q` 再回车提前交卷。 |
| `play note hello kernel` | 把一行文字写到 `play-note`。再用 `play note` 或 `cat play-note` 读回。重新写入会替换这张便签，用 `rm play-note` 可腾出它占用的一个槽。 |
| `play move` | 完成实验十二的显示和键盘输入、在启动 shell 前开启显示服务后再玩。点进 QEMU 图形窗口，按方向键移动青色方块，走到金色格子或按 Esc 就回到 shell。 |

想改玩法可以看 [play.c](play.c) 与 [move.c](move.c)。程序从同一个用户态入口读参数，计时用 sleep，答题时用 read/write，便签用整文件读写，移动方块时每次提交一幅新画面。中途也可以回到 shell，照常使用自己的 editor 和 cat。
