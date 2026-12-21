# VirtIO-drivers-rs

[![crates.io page](https://img.shields.io/crates/v/virtio-drivers.svg)](https://crates.io/crates/virtio-drivers)
[![docs.rs page](https://docs.rs/virtio-drivers/badge.svg)](https://docs.rs/virtio-drivers)
[![CI](https://github.com/rcore-os/virtio-drivers/workflows/CI/badge.svg?branch=master)](https://github.com/rcore-os/virtio-drivers/actions)

VirtIO guest drivers in Rust. For **no_std** environment.

## Support status

### Device types

| Device  | Supported |
| ------- | --------- |
| Block   | ✅        |
| Net     | ✅        |
| GPU     | ✅        |
| Input   | ✅        |
| Console | ✅        |
| Socket  | ✅        |
| Sound   | ✅        |
| RNG     | ✅        |
| 9P      | ✅        |
| ...     | ❌        |

### Transports

| Transport   | Supported |                                                   |
| ----------- | --------- | ------------------------------------------------- |
| Legacy MMIO | ✅        | version 1                                         |
| MMIO        | ✅        | version 2                                         |
| PCI         | ✅        | Memory-mapped CAM only, e.g. aarch64 or PCIe ECAM |

### Device-independent features

| Feature flag                 | Supported |                                         |
| ---------------------------- | --------- | --------------------------------------- |
| `VIRTIO_F_INDIRECT_DESC`     | ✅        | Indirect descriptors                    |
| `VIRTIO_F_EVENT_IDX`         | ✅        | `avail_event` and `used_event` fields   |
| `VIRTIO_F_VERSION_1`         | TODO      | VirtIO version 1 compliance             |
| `VIRTIO_F_ACCESS_PLATFORM`   | ❌        | Limited device access to memory         |
| `VIRTIO_F_RING_PACKED`       | ❌        | Packed virtqueue layout                 |
| `VIRTIO_F_IN_ORDER`          | ❌        | Optimisations for in-order buffer usage |
| `VIRTIO_F_ORDER_PLATFORM`    | ❌        | Platform ordering for memory access     |
| `VIRTIO_F_SR_IOV`            | ❌        | Single root I/O virtualization          |
| `VIRTIO_F_NOTIFICATION_DATA` | ❌        | Extra data in device notifications      |

## Examples & Tests

课程包不包含上游examples；以下链接打开固定上游提交的完整示例。课程仅修订本README的链接与使用提示，驱动源码和MIT许可证保持来源版本。

### [x86_64](https://github.com/rcore-os/virtio-drivers/tree/c5d3ea74d5896036c4760d6199c1a1cc1257b659/examples/x86_64)

### [aarch64](https://github.com/rcore-os/virtio-drivers/tree/c5d3ea74d5896036c4760d6199c1a1cc1257b659/examples/aarch64)

### [RISCV](https://github.com/rcore-os/virtio-drivers/tree/c5d3ea74d5896036c4760d6199c1a1cc1257b659/examples/riscv)

### [hexagon](https://github.com/rcore-os/virtio-drivers/tree/c5d3ea74d5896036c4760d6199c1a1cc1257b659/examples/hexagon)

The complete upstream examples can display device information and a GUI window in QEMU.

<img decoding="async" src="https://github.com/rcore-os/virtio-drivers/raw/c5d3ea74d5896036c4760d6199c1a1cc1257b659/examples/riscv/virtio-test-gpu.png" width="50%">
