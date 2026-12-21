# 256 MiB 内存里有多少页可以分给用户

按每页 4096 字节算，256 MiB 一共有 65,536 页。固件、内核、文件镜像和其他保留区也在这里。对照[内核功能规范](../../../docs/spec.pdf)的布局表，扣掉它们，最后能交给实验四分配器的是 40,925 页。

运行 `oslab_judge_lab_2_group_platform_testcase()`。三项检查会留下四条记录。

| 用例 | 看哪里 |
| --- | --- |
| `platform.constants` | C 的 `include/oslab/platform.h` 和 Rust 的 `config/platform.rs` 各读一遍，核对 13 个常量。 |
| `platform.boundaries` | 对七个地址分别取所在的整页，再判断它属于保留区、普通页池，还是已经超出 RAM。 |
| `platform.reservations` | 对照 11 段保留区的先后顺序和边界，重算普通页数。 |

最后一个合法的 RAM 字节是 `0x8fffffff`。`0x90000000` 已经在区间外。这里读的都是声明和链接地址，还不用创建或分配页。
