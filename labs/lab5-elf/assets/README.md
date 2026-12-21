# 课程用户程序可以带哪些程序头

[用户 ELF 检查工具](../../support/judge/host/elf_check.py)从 [user-elf.json](user-elf.json) 读取允许出现的程序头类型。`PT_LOAD` 告诉装载器把哪些字节放进内存。表里的其他类型各有用途，不能看见一个程序头就分配一段内存。

实验五的内核自己读取程序头，按[内核功能规范](../../../docs/spec.pdf)检查范围和权限。这个 JSON 文件只供宿主工具使用。想看节表缺失时仍能运行的例子，见[装载组](../loader/README.md)。
