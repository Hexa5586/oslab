# 用编辑器改文件，再让 cat 读

三轮分别使用独立镜像，每张有 8 个普通槽，每槽 102400 字节，总长 823296 字节。镜像里有 C 的 shell、cat 和 Rust 的 editor、rm。画面固定 30 列、30 行，前 28 行显示正文，第 29 行显示状态，第 30 行显示命令或提示。

整组调用 `oslab_judge_lab_11_group_shell_file_testcase()`。 本组每项开始后限时 60 秒。

## `shell.file-roundtrip · SHELL-FILE-01`　按键、画面和文件内容都要对上

同一次调用依次运行 `roundtrip`、`modes-scroll`、`capacity`。每次在提示符后按回车提交命令。按 Esc 回普通模式，冒号命令也以回车结束。按下列步骤检查终端重绘结果，再逐字节检查每次 `cat` 的输出。

- roundtrip、modes-scroll、capacity　`oslab_judge_lab_11_case_shell_file_roundtrip_testcase()`

### 第一轮　保存三行，改掉末字节

在提示符后输入 `editor filenote`。按 `i`，依次写入 `[[FILE-BEGIN]]`、`value=1` 和 `[[FILE-END]]X`。第一行末尾发送 LF，第二行末尾发送连续的 CR 和 LF，最后的 X 之后不换行。按 Esc，输入 `:wq` 并回车，随后执行 `cat filenote`。两处分行各应只保存一个 LF，合计 36 字节。

再用 `editor filenote` 打开。连按两次 `j` 到第三行，按 `$` 到 X，按 `x` 删除，按 `a` 输入 Y。按 Esc，执行 `:wq`。第二次 `cat filenote` 应当只有末尾的 X 变成 Y，仍是 36 字节。

输入 `rm filenote`，再试 `cat filenote`。应只得到 `cat: file not found` 和一个 LF，退出值为 1。每次退出编辑器都要恢复终端，应用结束后 shell 重新取得输入。最后输入 `exit`，shell 以 0 退出，标准输入不再归它所有。

### 第二轮　滚动以后再保存

打开 `editor scrollnote`。第一行是 `0123456789` 连写四遍、一个 Tab 和 Z。后面是 `row01` 到 `row32`，行间一个 LF，末尾没有 LF。方向键有两种常见编码，CSI 以 Esc 和左方括号开头，SS3 以 Esc 和大写 O 开头，最后的 A、B、C、D 分别表示上、下、右、左。

在普通模式依次按 CSI 右、CSI 下、SS3 上、SS3 左，再按 `$`。第一行应显示 `5678901234567890123456789`、四个空格和 Z，光标在第 30 列。按 `0` 回行首。按 `i`，输入 A 和 Tab，屏幕开头应是 A、三个空格和原来的数字。按 CSI 右、SS3 左，光标依次位于第 6、5 列，仍为 `INSERT`。再按 CSI 下、SS3 上，输入 B，按 Esc。此时 `:q` 应被拒绝，第 29 行显示 `NORMAL`，第 30 行提示 `editor: unsaved; use :w/:q!`。

按 `0dd` 删掉首行，`row01` 成了首行。按 `o` 开新行，输入 `new`、Tab 和 `line`，按 Esc。按 `j0i`，在 `row02` 行首退格一次，发出 DEL，删去前一个 LF。按 Esc，按 `$a`，输入感叹号，按 Esc。执行 `:w` 后，第二行显示 `new linerow02!`，光标在第 2 行第 14 列，提示 `editor: saved`。

连按 30 次 `j`，按 `$`，此时首行是 `row05`，第 28 行是 `row32`，光标在第 28 行第 5 列。按 `a` 输入 `discard`，按 Esc。执行 `:q!` 放弃它。回到 shell 输入 `cat scrollnote`。第一行是 `row01`，第二行 `new` 和 `linerow02!` 之间保存的仍是一个 Tab，接着是 `row03` 到 `row32`，末尾没有额外的字节。

接下来三次打开 `editor empty`，每次退出后用 `cat empty` 读回。初次打开时第一行为空，第二行显示 `~`，光标在第 1 行第 1 列。直接 `:q` 后，文件是空的。第二次按 `i` 输入 Q，按 Esc，`:wq` 后只读到 Q。第三次按 `dd` 删除唯一一行，执行 `:wq` 后再次读到空文件。最后输入 `exit`。

### 第三轮　只剩一个字节的空间

打开 `editor fullnote`，文件已有 102399 个 A，没有 LF。按 `i` 输入 B 和 C。B 可以插到文件开头，C 应被拒绝。画面仍在 `INSERT`，首行是 B 和 29 个 A，光标在第 1 行第 2 列，第 30 行提示 `editor: full`。按 Esc，执行 `:wq`。`cat fullnote` 应恰好输出 B 和 102399 个 A，没有 C 或额外换行。执行 `rm fullnote` 后再读，应报告文件不存在。最后输入 `exit`。
