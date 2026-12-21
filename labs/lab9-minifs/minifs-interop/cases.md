# Rust 程序读写同一种文件

另取一张含 `seed=abc` 的镜像，查找 `minifs-rust`，按实际文件长度创建无参数任务。两种内核都运行这一项。

整组调用 `oslab_judge_lab_9_group_minifs_interop_testcase()`。

## `Rust-wrapper-roundtrip · FILE-09`　写入、读回、清空和删除

创建 `rust-check`，写入 `RUST`，读回应为相同的 4 字节。覆盖为空后读到 0 字节，删除后再读得到 `-2`。程序正常退出，`join` 返回 0，`reason=1`、`status=0`。

- `oslab_judge_lab_9_case_Rust_wrapper_roundtrip_testcase()`
