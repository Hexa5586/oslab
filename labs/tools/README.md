# 实验生产与判定工具

从课程根目录执行 `make assets`，直接生产全部公开输入、普通体验资源和完整固定资源。编译依赖写在 `labs/build.py` 与实际模块生产器中，中间文件与普通编译日志保存在 `labs/build/`。

[catalog.toml](../catalog.toml)提供judge/TUI需要的实验归属、名称、选做标记、用例、阶段、变体、判据和分值。成品统一放在各模块的 `artifacts/`。修改用例时同步维护公开源码、生产器和catalog。

正常运行与旁路评判见[公共judge目录](../support/judge/README.md)。学生在所选内核工程执行 `make build/run/judge`。
