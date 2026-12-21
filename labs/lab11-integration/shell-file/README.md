# 实验十一　保存后再打开

`oslab_judge_lab_11_group_shell_file_testcase()` 只检查一项 `shell.file-roundtrip`，分三轮。每轮换一张独立的镜像。输入程序会等到提示符或画面出现再送键，不用手动补回车。

- `roundtrip` 先存三行，末尾是 X。第二次打开，只把 X 改成 Y。两次 `cat` 都应输出 36 字节。若多出一个空行，看看第二行末尾连续的 CR 和 LF 存成了几个字节。
- `modes-scroll` 按方向键、滚屏、插入 Tab，再丢弃一次修改。画面只有 30 列、28 行正文。Tab 在屏幕上占几列，和文件里存几个字节，要分开检查。
- `capacity` 打开一个已有 102399 个 A 的文件。在开头输入 B 和 C，只剩一个字节可写。看到 `editor: full` 后保存。`cat` 应输出一个 B 和原来的全部 A，末尾没有换行。

若第一轮就失败，先在自己的 shell 中用两字节文件试一次 `:wq` 和 `cat`，再试 `:q!`。完整按键和光标位置在[任务书的实验十一](../../../docs/lab-requirements.pdf)。
