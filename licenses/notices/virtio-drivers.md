# VirtIO 驱动与固定依赖许可说明

课程内的 `rcore-os/virtio-drivers` 为 0.13.0，固定提交
`c5d3ea74d5896036c4760d6199c1a1cc1257b659`，采用 MIT 许可。
完整上游许可原文位于 [LICENSE](../../kernel/rust-kernel/lib/virtio/vendor/virtio-drivers/LICENSE)。
本项目未修改上游驱动源码和MIT许可证；README仅修订链接与课程使用提示。`Cargo.lock` 固定包含可选 feature 和过程宏的源码构建依赖闭包。

| 固定依赖包 | 版本 | 下载源码声明的 SPDX 许可表达式 |
|---|---:|---|
| bitflags | 2.13.2 | MIT OR Apache-2.0 |
| embedded-io | 0.7.1 | MIT OR Apache-2.0 |
| enumn | 0.1.14 | MIT OR Apache-2.0 |
| log | 0.4.34 | MIT OR Apache-2.0 |
| proc-macro2 | 1.0.107 | MIT OR Apache-2.0 |
| quote | 1.0.47 | MIT OR Apache-2.0 |
| safe-mmio | 0.3.2 | MIT OR Apache-2.0 |
| syn | 2.0.119 | MIT OR Apache-2.0 |
| syn | 3.0.6 | MIT OR Apache-2.0 |
| thiserror | 2.0.21 | MIT OR Apache-2.0 |
| thiserror-impl | 2.0.21 | MIT OR Apache-2.0 |
| unicode-ident | 1.0.26 | (MIT OR Apache-2.0) AND Unicode-3.0 |
| virtio-drivers | 0.13.0 | MIT |
| zerocopy | 0.8.59 | BSD-2-Clause OR Apache-2.0 OR MIT |
| zerocopy-derive | 0.8.59 | BSD-2-Clause OR Apache-2.0 OR MIT |

本表记录固定依赖及其上游许可；依赖或来源改变时，按实际使用的源码更新本说明。上游驱动源码附带完整 MIT 文本；registry 依赖按固定 lockfile 从 crates.io 获取。

最终二进制交付须附上**实际**解析、链接依赖和构建配置对应的许可说明。这里记录源码阶段的固定依赖，不将其作为任意二进制的完整 SBOM。上游来源、裁剪范围和固定提交复现方法见 [第三方源码入口](../../kernel/rust-kernel/lib/virtio/vendor/README.md)。
