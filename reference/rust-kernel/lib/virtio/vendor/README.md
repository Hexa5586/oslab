# 固定第三方 VirtIO 驱动来源

工作目录：`reference/rust-kernel/lib/virtio/vendor`。`virtio-drivers/` 是 `rcore-os/virtio-drivers` 0.13.0，固定 commit `c5d3ea74d5896036c4760d6199c1a1cc1257b659`。保留上游 `Cargo.toml`、MIT `LICENSE` 与 `src/`；上游 README 仅修订链接与课程使用提示。上游 examples、媒体资源、CI 与 toolchain override 不在课程包。README中的示例链接指向该固定commit的上游页面，不要求课程包包含示例工程。课程生成的 `Cargo.lock` 是交付依赖快照，该上游 commit 作为来源基线，课程修补在下方单独说明。

课程修补：`src/device/input.rs` 在停用事件与状态队列后，解除事件缓冲尚未完成的共享；`src/queue.rs` 提供仅供库内析构使用的取消操作，沿用描述符保存的物理地址、原缓冲、长度和方向调用 HAL 的 `unshare`。这使拒绝绑定或正常释放 Input 设备时也能归还 bounce 缓冲；事件缓冲一直存活到解除完成。公开驱动与 HAL 接口不变，保留原 MIT 许可。

Input 初始化还将 `finish_init` 提前至首次队列通知之前：先设置 `DRIVER_OK`，再通知设备使用预投递的事件缓冲，符合 Virtio 初始化顺序。该调整不改变公开接口、缓冲所有权或清理规则。

完整上游来源见[固定提交](https://github.com/rcore-os/virtio-drivers/tree/c5d3ea74d5896036c4760d6199c1a1cc1257b659)，课程依赖快照保存在本目录`virtio-drivers/Cargo.lock`。

日常构建使用 `--locked --offline`。这是维护复现过程，不是课程 driver build 的前置。上游源内条件编译的 tests/fake 模块保留其真实来源，不抽取成课程验收；正常 target 构建不运行它们。完整依赖声明见 [notices](../../../../../licenses/notices/virtio-drivers.md)。本来源导入不证明 GPU/Input 在实际 QEMU 上可用，平台必须自行提供 MMIO 与 DMA lease 接口。
