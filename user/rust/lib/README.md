# 在 Rust 用户程序里传递一段字节

[rm](../apps/rm/src/lib.rs) 调用 `file_delete(name)`。`name` 是一个 `&[u8]`。顺着 [app](app/src/lib.rs) 往下看，传给 `ecall` 的是这段字节的首地址和长度。名字结尾的 NUL 在取 `argv` 时已经去掉。文件不存在时，`file_delete` 原样返回 `-2`，`rm` 自己决定写哪一行提示。

| 库 | 看源码时可以找什么 |
| --- | --- |
| [abi](abi/src/lib.rs) | `#[repr(C)]` 的记录布局、字段偏移和错误号 |
| [syscall](syscall/src/lib.rs) | `a7` 传调用号，`a0` 到 `a5` 传参数，`a6` 清零，`a0` 带回结果。`exit` 不返回 |
| [app](app/src/lib.rs) | 入口宏、`argv_bytes`、文件读写、短写重试和 `spawn` |
| [brk](brk/src/lib.rs) | `brk(0)` 读堆尾。申请失败时原值不变。`oslab_rust_sbrk` 成功时返回原堆尾，失败时返回全为 1 的指针并记下 `ENOMEM` |
| [mq](mq/src/lib.rs) | `ordinary_message` 填普通消息，`mq_recv` 取一条记录，`completion_event` 判断其中有没有子任务的退出信息 |
| [graphics](graphics/README.md) | 选做实验启用 `graphics-v1` 后，图像和输入调用返回 `Result` |

## 选做　读到空文件还是已经到了目录末尾

`file_next(0, &mut info)` 从第一个槽开始查。返回正数表示找到一项，即使它是空文件也一样。读名字时只取 `&info.name[..info.name_length as usize]`，再把刚才的返回值作为下一次的起点。返回 0 表示没有下一项，原来的 `info` 仍然保留。返回负数时先处理错误。

知道文件名时，`file_stat(name, &mut info)` 可以直接查它的实际字节数。`file_rename(old, new)` 给文件改名。两者成功时都返回 0。

## 哪些东西需要保留到调用结束

`spawn_argument(b"two words")` 描述一个参数，空格也在里面。描述符只存地址和长度，不拥有那段字节。若从临时数组取切片构造参数，必须让原数组活到 `spawn` 返回。在此之前也别覆盖它。直接用 `spawn(name, &[], queue)` 时，参数表为空，内核仍会给新程序准备 `argv[0]`。

文件和队列调用遇到错误通常直接返回负数。`oslab_rust_sbrk` 失败时用 `oslab_rust_errno()` 读错误号，后续成功不会清掉旧值。图形调用则把正的错误号放进 `Err`。追踪同一次调用时，留意自己看的是寄存器还是库的返回值。

这些 crate 的本地依赖都在本目录内，构建方式见 [Rust 用户程序](../README.md)。
