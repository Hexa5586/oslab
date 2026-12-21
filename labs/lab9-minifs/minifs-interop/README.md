# 用 Rust 把一个文件从写入读到删除

`oslab_judge_lab_9_group_minifs_interop_testcase()` 只跑一个用例。在 C 内核上也用这份 Rust 用户程序。它从自己的镜像里装入 `minifs-rust`，不带参数。

先创建 `rust-check`，写入 `RUST`，读回四个相同的字节。再把内容覆盖为空，读取得到 0。删除后再读，应当得到 `-2`。最后两次读都没有字节返回，能从返回值看出哪一次文件还在吗？

程序退出后，`join` 应返回 0，结果中的 `reason=1`、`status=0`。若程序已经输出了预期文字，仍需核对退出和回收。[同章的文件操作](../minifs/README.md)能帮你单独检查覆盖、空文件和删除。
