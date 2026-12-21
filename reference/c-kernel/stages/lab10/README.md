# 实验十　同一个名字，两种打开方式

在提示符后分别输入 `cat notes` 和 `notes`。两次都找到了这个文件，第二次为什么还会报错？

## 等到可以自己打字

在本目录执行 `make build` 和 `make run`。先让实验十的测试跑完。在 [services.c](src/services.c) 的 `services_run_shell` 中，内核重新挂载课程镜像，先跑 `files` 建立 `notes`，再启动交互用的 shell。看到提示符以后，一行一行试。

```text
cat notes
notes
rm notes
cat notes
notes
exit
```

第一次 `cat` 读到了 `Hello from MiniFS!`。紧接着单独输入 `notes`，shell 会尝试把它作为程序启动，得到 `-8`。删除后再试，`cat` 这次仍然启动了，只是找不到要读的文件。最后单独运行 `notes`，找不到程序的是 shell，错误码是 `-2`。

## 哪一次该等通知

对照 [services.c](src/services.c) 中的 `spawn` 和 [mq.c](src/mq.c) 中的完成通知。子任务创建失败时，父任务凭什么知道不必等？如果子任务很快退出，父任务稍后才开始接收，通知又存在哪里？

[查看这一阶段的改动](changes.patch)。用 `make judge` 选实验十，10 个用例共 20 条记录。测试返回后仍能使用 shell，最后输入 `exit` 关机。

## 一条命令经过几层内核栈

执行 `make build` 后，打开本阶段 `build/obj/stages/lab10/src/` 下的 `services.c.su` 和 `elf.c.su`。分别找 `spawn`、`elf_load`，看名字后面的字节数。标了 `static` 的这一行只算这个函数本身。`elf_load` 执行时，`spawn` 里的参数副本还在用，所以这两个数字要相加。实际调用路径上还有其他函数和陷阱帧。

再看 [argv_stack.c](src/argv_stack.c)。最多 32 个参数，算上 `argc`、指针表和两个空指针，一共 35 个八字节。新申请的用户栈已经清零，为什么可以只拷贝字符串正文？
