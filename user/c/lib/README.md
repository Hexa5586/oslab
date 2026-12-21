# 从一次 write 读到 ecall

[cat](../apps/cat/main.c) 读到多少字节，就请 [oslab_write_all](app/include/oslab/output.h) 写多少字节。它每次调用 `oslab_sys_write`，根据实际写出的长度推进指针。[syscall.c](syscall/src/syscall.c) 把描述符、地址和长度放进 `a0`、`a1`、`a2`，把调用号 64 放进 `a7`。执行 `ecall` 后，`a0` 里就是这次的结果。

编译时加入 `user/c/include` 和各库的 `include`。应用可以引入 [oslab/app.h](app/include/oslab/app.h)，也可以只引入用到的头文件。[oslab_abi.h](../include/oslab_abi.h) 给出系统调用号、错误号和记录布局。

| 从这里看 | 调用结果 |
| --- | --- |
| [syscall](syscall/include/oslab/syscall.h) | `read`、`write` 返回字节数，`sleep`、`yield` 成功返回 0。错误直接返回负数。`exit` 不返回 |
| [file](app/include/oslab/file.h) | 读成功返回文件字节数。选做的 `file_next` 返回下次查询的位置，到末尾返回 0。其他文件操作成功返回 0。名字长度不包括末尾的 NUL |
| [spawn](app/include/oslab/spawn.h) | 创建成功得到正任务号，失败得到负错误码。用调用者自己的空队列收完成通知 |
| [mq](mq/include/oslab/mq.h) | 创建成功得到正队列号。发送、接收和删除成功都返回 0。收到一条记录后，先看 `kind` 再解读内容 |
| [brk](brk/include/oslab/brk.h) | `oslab_sys_brk(0)` 查询堆尾。请求被拒时堆尾保持原值 |
| [graphics](graphics/README.md) | 选做实验单独启用。函数失败返回 `-1`，另读 `oslab_graphics_errno` |

## 两个容易数错的地方

`cat notes` 一共有两个词，所以 `spawn` 的 `argc` 是 2。程序名单独传，内核会把它放进 `argv[0]`。参数数组只需一项，描述 `notes` 这 5 个字节。只有程序名时，`argc` 是 1，数组指针传 `NULL`。

`oslab_sbrk(4096)` 成功时给出扩展前的堆尾，也就是新空间的起点。它在用户态调用 `brk`，没有单独的系统调用号。失败时得到 `(void *)-1`，并把 `oslab_errno` 设为 `ENOMEM`。这和图形库的错误号分开保存，两者都不会在成功后主动清零。先看返回值，再决定要不要读错误号。
