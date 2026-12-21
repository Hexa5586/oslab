# 换一张镜像，seed 里是什么

[driver.c](driver.c) 调用的挂载、查找和卸载接口，声明在 [C 工程的 core-services.h](../../../kernel/c-kernel/include/oslab/core-services.h) 里。Rust 同学可以在 [lab_api.rs](../../../kernel/rust-kernel/lib/lab_api.rs) 找到同名声明。

写好这三个函数，卸载自己的练习镜像，在关机之前加入一次调用。C 用 `oslab_judge_lab_9_group_mount_testcase();`，Rust 用 `unsafe { lab_api::oslab_judge_lab_9_group_mount_testcase() };`。

运行 `make build`，再 `make judge`。展开实验九，选择“挂载、换根和卸载”。本组有 26 项。先对照这两项，看自己的内核能不能决定该用哪张镜像。

- `oslab_judge_lab_9_case_replace_root_testcase()` 先挂一张合法镜像，读出 `seed=abc`。不卸载，直接挂另一张合法镜像。这回 `seed` 在最后一个槽，内容应是 `xyz`。新镜像从奇数地址开始，槽的容量也不全相同。卸载后再查 `seed`，应当返回 `-2`，指针和长度都清零。
- `oslab_judge_lab_9_case_bad_magic_testcase()` 试着换上一张文件头损坏的镜像。挂载返回 `-22`，原来的 `seed` 仍能读到。先检查完整张候选镜像，再决定是否替换旧根。

借来的文件指针只在对应内容仍然有效时使用。修改文件、换根或卸载后要重新查找，不能拿先前的指针判断新镜像里有什么。

其余坏镜像的修改位置列在[任务书](../../../docs/lab-requirements.pdf)的实验九。挂载检查做完，可以去试[用户文件操作](../minifs/README.md)。改用实验九基础入口后，去掉单独跑挂载组的一行。
