# 内核跑起来以后，能用它做什么

按[指导书的实验五](../docs/lab-manual.pdf)写好装载和任务回收以后，可以先让一个用户程序说声你好。进自己的内核工程，用[指导书里的辅助函数](../labs/support/teaching/README.md)运行 `hello`，再试一次不带文件名的 `cat`。两次都能回到内核，退出值却一个是 0，一个是 2。

从实验九开始，我们会用到同一个小文件 `notes`。

| 现在做到哪里 | 可以试什么 |
| --- | --- |
| 实验九　会挂载 MiniFS，能按名字读写 | 运行 `files`。它把 `Hello from MiniFS!` 和一个换行写进 `notes`，删除以后还会重建它 |
| 实验九　用上实验七的参数栈 | 在同一次挂载中运行 `files-rw`，再运行 `cat-notes`，从另一个程序读回这 19 个字节 |
| 实验十　能从文件启动程序，并交接标准输入 | 进入 [shell](c/apps/shell/README.md)，键入 `cat notes`。两个词都是参数，第一个词还决定装入哪一个 ELF |
| 实验十一　能连续执行几条命令 | 用 [editor](rust/apps/editor/README.md) 改文件，[cat](c/apps/cat/README.md) 读回来，[rm](rust/apps/rm/README.md) 删除 |

文件改动留在本次 QEMU 的内存里。关机再启动会重新装入初始镜像。刚进 shell 时没有 `notes`，可以用 `editor notes` 建一个。实验十的示例在进 shell 前特意运行了 `files`。

## 在同一个 shell 里读两次文件

先在实验十一的交互提示符后输入 `editor notes`，按小写 `i`，输入 `Hi`，不要按回车。按 Esc，输入 `:wq` 并回车。等 `oslab>` 回来，逐行试试下面的命令。

```text
wc notes
hexdump notes
cp notes bak
rm notes
grep Hi bak
```

`wc` 会打印 `0 1 2 notes`。两个字母拼成一个词，为什么行数是零？看 `hexdump` 左边的偏移和中间的 `48 69`。文件在第二个字节后就结束了，里面没有换行符 `0a`。最后一条命令仍能在副本里找到 `Hi`。现在可以用 `rm bak` 腾出副本占的槽。若已有同名副本，先选一个没用过的名字，`cp` 不会覆盖它。

### 从提示符启动哪些程序

这些命令是当前课程镜像中的用户程序。把命令和参数用空格隔开，直接在 `oslab>` 后键入。这里的 shell 只接受可打印的 ASCII 命令行和分隔空白，不解释引号、通配符、重定向或管道。

| 可以试的命令 | 观察什么 |
| --- | --- |
| `echo hello kernel` | 打印参数，词间留一个空格，最后换行 |
| `calc 6 x 7` | 打印 42。两个操作数是带符号的 32 位十进制整数，运算用 64 位。支持 `+`、`-`、`x`、`/` 和 `%`，除法向零取整，乘号用小写 x |
| `touch empty` | 建立空文件。已有文件保留原内容 |
| `cp notes bak` | 复制所有字节，包括中间的零。目标名字必须空闲 |
| `wc notes` | 依次打印换行符个数、以 ASCII 空白分隔的词数、字节数和文件名 |
| `hexdump -n 16 cat` | 看程序前 16 个字节。开头的 `7f 45 4c 46` 是 ELF 标志。省略 `-n 16` 会显示整个文件 |
| `grep Hi notes` | 按大小写找包含 `Hi` 的行，按原文匹配，不用正则表达式。每个匹配行输出一次，末尾补换行。没找到时直接回到提示符 |
| `head -n 2 notes` | 显示前两行。省略 `-n 2` 时最多显示十行。末行若没有换行符，输出紧挨着提示符 |

`head` 和 `hexdump` 的 `-n` 后面跟 0 到 4294967295 的十进制整数。它们也得先读完整个文件。以上读文件的命令与 `cat` 一样，最多能读 102400 字节，装不下时会提示 `file too large`。

### 接通选做文件接口后

| 命令 | 需要的调用 | 观察什么 |
| --- | --- | --- |
| `ls`、`ls -l` | `file_next` | 按槽号依次列出文件，跳过空槽。加 `-l` 时名字前是实际字节数 |
| `stat notes` | `file_stat` | 只查一个名字，输出和 `ls -l` 中对应的那行相同 |
| `mv notes saved` | `file_rename` | 只改名，内容和所在槽不变。可以改成原名，不能占用另一个文件的名字 |

三份程序也已装进镜像。内核对未实现的调用返回 `-38` 时，程序会提示还需要选做文件接口。想试试另外的倒计时、便签和图形方块，见 [play 的安装和玩法](../labs/support/teaching/playground/README.md)。

## 从哪份源码看起

[C 工程](c/README.md) 提供 shell、cat 和上面的 11 个命令，[Rust 工程](rust/README.md) 提供 editor 和 rm。无论内核用哪种语言写，运行的都是同一批应用。选做实验另有 [mGBA](mgba/README.md)。

课程包已经备好程序和镜像。一般在自己的内核工程执行 `make build` 和 `make run`，检查[公开用例](../labs/README.md)时再用 `make judge`。修改用户程序时才需要单独构建这里的 ELF。它们由你的内核装入用户地址空间，不能作为宿主命令执行，也不能当作 QEMU 启动的内核。

查文件时留意两个位置。`teaching/hello-c.elf`、`teaching/hello-rust.elf` 和 `teaching/files.elf` 是课程资源目录里的名字，成品在 [teaching/artifacts](../labs/support/teaching/artifacts/)。在 shell 输入的 `cat`、`editor` 等名字，则要去当前挂载的 MiniFS 镜像里找。

## 写一条自己的命令

实验十一里，自己的内核已经能在 `oslab>` 后启动 `cat`。这时可以给它装一个自己写的程序。先在 `oslab>` 输入 `exit` 返回 Ubuntu。应用用 C 还是 Rust，和内核用什么语言无关。

| 想用哪种语言写程序 | 构建工具会读这份文件 | 在自己的内核目录里执行 |
| --- | --- | --- |
| C | [user/c/apps/myapp/main.c](c/apps/myapp/main.c) | `make build app=c && make run` |
| Rust | [user/rust/apps/myapp/src/main.rs](rust/apps/myapp/src/main.rs) | `make build app=rust && make run` |

1. 先用原来的模板。在 Ubuntu 的 `~/oslab/kernel/c-kernel` 或 `~/oslab/kernel/rust-kernel` 中，选自己写内核的那个目录，运行表中一条命令。看到“已装入 myapp”和“内核已构建”后，等内核进入 shell。输入 `myapp SDU` 会看到 `Hello, SDU!`。只输入 `myapp` 会看到 `Hello, world!`。
2. 输入 `exit`。另存想保留的代码，把 [C 便签示例](examples/notes/main.c) 或 [Rust 便签示例](examples/notes/main.rs) 的完整内容复制到表中相应的文件。只编辑 `examples/notes/` 下的文件不会改变构建结果。
3. 保存，再执行同一条构建和运行命令。在新启动的内核里输入下面几行。构建提示里的 `myapp SDU` 也能用，但那样文件里就有三个字节了。

```text
myapp Hi
cat notes
wc notes
hexdump notes
myapp Bye
cat notes
myapp
```

第一次输入的两个词分别在 `argv[0]` 和 `argv[1]`。程序把第二个词写进新建的 `notes`，把 `saved notes` 写到终端。文件中只有 `48 69`，所以 `wc` 显示 `0 1 2 notes`，`cat` 打印的 `Hi` 紧挨着下一次提示符。

再写 `Bye` 时，创建同名文件返回 `-17`。程序提示 `notes exists` 就退出，第二次 `cat` 仍能读到 `Hi`。少写或多写一个词会得到 `usage: myapp WORD`。如果第一次就提示重名，先读一读原来的文件。若提示 `write failed`，说明空文件已经建好，写入那一步失败了。

### 从源码到提示符

[构建工具](../tools/minifs/student_app.py)在当前内核工程的 `build/myapp/c/` 或 `build/myapp/rust/` 生成 `myapp.elf` 和 `ramdisk.img`。它把整个 ELF 以 `myapp` 为名装入 MiniFS 的最后一个空闲普通槽，再把这份镜像链接进内核。ELF 最多 102400 字节。每次修改都要重新带上 `app` 构建。`make run` 只启动上次成功构建的内核。普通 `make build` 恢复课程镜像，Ubuntu 里的源码还在，运行时新建的便签只留到本次关机。

[shell](c/apps/shell/main.c) 通过 `spawn` 请求内核按名字装入程序。C 的 [启动代码](c/start.S) 调用 `main`，Rust 的 [入口宏](rust/lib/app/src/lib.rs) 调用 `app_main`。这两个入口都会把返回值交给 `exit`。便签程序用 0 表示成功、1 表示操作失败、2 表示参数有误。

### 从系统调用找到用户库

点表中的 C 头文件或 Rust 模块就能看参数、返回值和使用条件。两套库各有一份总览，可从 [C 用户库](c/lib/README.md) 或 [Rust 用户库](rust/lib/README.md) 开始。调用号、错误号和记录布局见 [C 的 oslab_abi.h](c/include/oslab_abi.h) 和 [Rust 的 abi](rust/lib/abi/src/lib.rs)。

| 想做什么 | 系统调用与编号 | C 声明 | Rust 实现 |
| --- | --- | --- | --- |
| 读键盘、写终端、退出、睡眠、让出处理器 | `read` 63、`write` 64、`exit` 93、`sleep` 101、`yield` 124 | [syscall.h](c/lib/syscall/include/oslab/syscall.h) | [basic](rust/lib/syscall/src/lib.rs) |
| 查询和移动堆尾 | `brk` 214 | [brk.h](c/lib/brk/include/oslab/brk.h) | [brk](rust/lib/brk/src/lib.rs) |
| 创建、发送、接收、销毁消息队列 | `mq_create` 1024、`mq_send` 1025、`mq_recv` 1026、`mq_destroy` 1027 | [mq.h](c/lib/mq/include/oslab/mq.h) | [mq](rust/lib/mq/src/lib.rs) |
| 创建、删除、读取、覆盖文件 | `file_create` 1028、`file_delete` 1029、`file_read` 1030、`file_write` 1031 | [file.h](c/lib/app/include/oslab/file.h) | [app](rust/lib/app/src/lib.rs) |
| 从 MiniFS 启动前台程序 | `spawn` 1032 | [spawn.h](c/lib/app/include/oslab/spawn.h) | [app](rust/lib/app/src/lib.rs) |
| 提交画面、读输入事件，实验十二选做 | `display_submit` 1033、`input_read` 1034 | [graphics.h](c/lib/graphics/include/oslab/graphics.h) | [graphics](rust/lib/graphics/src/lib.rs) |
| 列目录、查属性、改名，实验九选做 | `file_next` 1035、`file_stat` 1036、`file_rename` 1037 | [file.h](c/lib/app/include/oslab/file.h) | [app](rust/lib/app/src/lib.rs) |

**沿着便签读 C 代码。** [app.h](c/lib/app/include/oslab/app.h) 汇总了常用声明。[string.h](c/lib/app/include/oslab/string.h) 里的 `oslab_strlen` 计算正文长度。[file.c](c/lib/app/src/file.c) 的 `oslab_sys_file_write` 把名字、正文的地址和长度交给 [app_syscall.c](c/lib/app/src/app_syscall.c) 执行 `ecall`。[output.h](c/lib/app/include/oslab/output.h) 里的 `oslab_write_text` 则通过 `oslab_write_all` 调用 [oslab_sys_write](c/lib/syscall/src/syscall.c)，把提示写到标准输出。

C 模板已链接基础调用、文件和字符串函数。想用堆、队列或 `spawn`，除了引入 `oslab/app.h`，还要在 [myapp 的 Makefile](c/apps/myapp/Makefile) 中、`include ../../app.mk` 之前按需加上相应的行。

```makefile
LIB_SOURCES += lib/brk/src/brk.c     # 用户堆
LIB_SOURCES += lib/mq/src/mq.c       # 消息队列
LIB_SOURCES += lib/app/src/spawn.c   # 启动前台程序
```

**沿着便签读 Rust 代码。** [myapp 的 Cargo.toml](rust/apps/myapp/Cargo.toml) 已引入 `oslab_app`。在 [app/src/lib.rs](rust/lib/app/src/lib.rs) 中，`argv_bytes` 借用一个参数，`file_write` 将切片拆成地址和长度，`write_all` 负责把提示写完。同一文件开头的 `pub use` 还引出了 `basic`、`brk`、`mq`。例如读键盘可查 `oslab_app::basic::oslab_rust_sys_read`。

两套模板都需要另行接入图形库，做实验十二时可看 [C 接入说明](c/lib/graphics/README.md) 或 [Rust 接入说明](rust/lib/graphics/README.md)。库里已有封装的选做调用仍需内核提供相应服务。

### 再玩一局

在内核目录执行 `make build app=lamps && make run`，在 `oslab>` 后输入 `lamps`。试着让[夜班点灯](c/apps/lamps/README.md)的七盏灯都亮起来，或输入 `q` 回车退出。它只用串口，写完实验十一就能玩。
