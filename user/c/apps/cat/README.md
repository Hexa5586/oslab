# cat 把读到的字节写回去

在 `oslab> ` 后输入 `cat notes`。如果文件只有两个字母 `Hi`，屏幕上会出现

```text
oslab> cat notes
Hioslab>
```

[main.c](main.c) 先用 `argv[1]` 里的名字读取整个文件，再按返回的字节数写到 fd 1。文件里的零字节也照写，末尾不添换行。空文件自然没有正文。一次只写出一部分时，[oslab_write_all](../../lib/app/include/oslab/output.h) 从剩下的部分继续写。

缓冲区长 `OSLAB_MINIFS_SLOT_SIZE`，也就是 102400 字节。它是一个静态数组，装载时在 `.bss` 中清零，不占用用户栈，也不需要 `brk`。这是课程镜像中一个普通槽的容量。`file_read` 必须一次读完整个文件，装不下时返回 `-90`，不会交给 `cat` 一段残缺的内容。

| 调用 | 程序输出 | 退出值 |
| --- | --- | --- |
| `cat` | `usage: cat NAME` | 2 |
| `cat dir/notes` | `cat: invalid name` | 1 |
| `cat notes`，文件不存在 | `cat: file not found` | 1 |
| `cat mgba`，文件超过 102400 字节 | `cat: file too large` | 1 |
| `cat notes`，读取和输出都成功 | 文件原有的全部字节 | 0 |

其他读取或写出错误也以 1 退出。要单独编译，在本目录执行 `make all`，产物是 `build/cat.elf`。工具链和构建选项见 [C 用户程序](../../README.md)。
