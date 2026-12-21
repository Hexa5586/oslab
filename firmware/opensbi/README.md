# 课程自带的 OpenSBI 固件

`fw_dynamic.bin`是RV64 generic平台的OpenSBI预编译固件，取自课程固定的Ubuntu `opensbi 1.8.1-1`包；启动横幅显示`OpenSBI v1.8`。QEMU先由它在M态启动，再进入我们编写的S态内核；C/Rust学生工程与两个参考工程共用这份文件。

正常使用只需在所选内核工程执行`make run`、`make judge`或`make debug`。`tools/course_paths.py`统一给出固件路径，启动器不读取宿主系统安装的OpenSBI。整个内核工程移到其他目录后，仍从保留的`~/oslab/firmware/opensbi/fw_dynamic.bin`读取，和课程预编译输入使用同一安装根。

固件原样提取自Ubuntu的`opensbi_1.8.1-1_all.deb`，其中的`usr/lib/riscv64-linux-gnu/opensbi/generic/fw_dynamic.bin`。`all`是该Debian包的架构标记；固件执行的指令集为RV64，amd64和arm64宿主使用同一文件。

- 实际下载来源：[Ubuntu包](https://archive.ubuntu.com/ubuntu/pool/main/o/opensbi/opensbi_1.8.1-1_all.deb)。固定课程环境也可从[Ubuntu快照](https://snapshot.ubuntu.com/ubuntu/20260920T000000Z/pool/main/o/opensbi/opensbi_1.8.1-1_all.deb)取得相同包。
- 包SHA256：`ba78a00c48dfc5d2adf2ea5f6d01dcbfe7019e132ff02d3c7207ead51d645a32`。
- 固件大小275928字节，SHA256：`b296d711ecb879489689109c0fd7e0698b5b9550725b4e50fac456bbd3ecbcdf`。
- [上游源码](https://github.com/riscv-software-src/opensbi)。随附的[COPYRIGHT](COPYRIGHT)原样保留包内版权、BSD许可及其他文件的许可说明。

维护时更换固件应同时更新这份来源说明与版权文件，并实际启动验证。普通构建、运行不下载或重新编译固件。
