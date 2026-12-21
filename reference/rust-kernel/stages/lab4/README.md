# 实验四　页可以交给谁

如果创建地址空间时用掉一张根表，刚才还空闲的物理页会少一张。那统计页池容量的测试应该在什么时候做？

## 倒过来读一遍

[对照前一个用户态阶段](changes.patch)，会发现只换了 [main.rs](src/main.rs)。用户程序第一次运行时，私有页表就已经在用了。现在从页池开始，走一遍建表和拆表的过程。

1. [physical_pages.rs](src/physical_pages.rs) 中，`oslab_page_alloc` 把一张普通页交给调用者。分走最后一张后再要一张，错误码和输出参数各该是什么？
2. 在 [memory_api.rs](src/memory_api.rs) 里看 `oslab_space_map`。映射成功后，地址空间接管这张页。若同一地址已有映射，刚才申请的那张页还得由调用者归还。
3. 为了一次复制几个跨页的字节，[user_copy.rs](src/user_copy.rs) 为什么要先检查整段范围？想一想第二张页没有写权限时，第一页末尾的内容应该怎样。
4. 顺着 `oslab_space_unmap` 和 `oslab_space_destroy` 看下去。记得把下级页表占的页也数进去。

## 第一次验收

在本目录执行 `make build`，再用 `make judge` 选实验四。入口先在 40,925 张普通页都空闲时检查分配和归还，再检查 Sv39。两组全对时有 14/16 条记录，9 个用例通过。

选整个实验四时，`vm.bad-pointer` 缺两条用户程序记录，显示 `NOT_RUN`，命令也会以非零状态结束。等实验七能处理输入，再到 `lab4-abi` 补上。
