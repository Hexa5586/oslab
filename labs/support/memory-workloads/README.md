# 可复用的用户程序启动与链接

本目录提供 `start.S` 与 `linker.ld`，供课程普通用户 ELF 的生产器复用。它们建立课程用户入口和静态段布局，不实现内核功能。

Sv39 的两个正常输入由 [abi/build.py](../../lab4-memory/sv39/abi/build.py) 编译，名称为 `sv39-abi-c.elf` 与 `sv39-abi-rust.elf`。公开组驱动通过学生正常任务、读写和空间 API 执行它们；用户结果页属于课程程序自己，不要求学生维护观察结构。

组入口、必要阶段与预期见 [Sv39 测试用例说明](../../../docs/lab-requirements.pdf)，唯一登记为 [catalog.toml](../../catalog.toml)。课程包已提供成品，学生直接从内核工程构建和调用，不必重编这些输入。
