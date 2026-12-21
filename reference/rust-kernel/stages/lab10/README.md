# 实验十　同一个名字，两种打开方式

在提示符后分别输入 `cat notes` 和 `notes`。两次都找到了这个文件，第二次为什么还会报错？

## 等到可以自己打字

在本目录执行 `make build` 和 `make run`。先让实验十的测试跑完。在 [main.rs](src/main.rs) 中，内核重新挂载课程镜像，先跑 `files` 建立 `notes`，再调用 [resources.rs](src/resources.rs) 里的 `run_shell`。看到提示符以后，一行一行试。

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

对照 [spawn.rs](src/spawn.rs) 中的 `spawn` 和 [mq.rs](src/mq.rs) 中的完成通知。子任务创建失败时，父任务凭什么知道不必等？如果子任务很快退出，父任务稍后才开始接收，通知又存在哪里？

在 [task.rs](src/task.rs) 里找到 `exit`。跟进 [stdio.rs](src/stdio.rs) 的 `on_task_exit`，看看是哪一步把标准输入交还给 shell。要是前台的 `read` 正在等键，输入权转手两次又回到了它手里，这一次读取还能继续吗？

[查看这一阶段的改动](changes.patch)。用 `make judge` 选实验十，10 个用例共 20 条记录。测试返回后仍能使用 shell，最后输入 `exit` 关机。
