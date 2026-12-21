"""显示固定学生 VM 的环境输入，不检查或修改宿主系统。"""
import argparse
from pathlib import Path
import platform
import tomllib


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("info",))
    parser.add_argument("--arch", choices=("amd64", "arm64"), help="默认显示当前客体架构；可显式查另一架构的安装输入")
    args = parser.parse_args()
    architecture = args.arch or {"x86_64": "amd64", "aarch64": "arm64"}.get(platform.machine())
    if architecture is None:
        parser.error("当前架构没有课程安装输入；可用--arch显式选择amd64或arm64查看")
    root = Path(__file__).resolve().parents[1]
    with (root / f"lock/{architecture}.lock.toml").open("rb") as stream:
        lock = tomllib.load(stream)
    with (root / "manifest/versions.toml").open("rb") as stream:
        rust = tomllib.load(stream)["rust"]
    print(f"环境：{lock['environment_version']}；Ubuntu 26.04.1 {architecture}")
    print(f"APT：{lock['snapshot_uri']}（{len(lock['apt_versions'])} 个固定包）")
    print(f"Rust：{rust['toolchain']}；目标：{', '.join(rust['targets'])}")
    print(f"Rust宿主：{rust['hosts'][architecture]}")
    print("此命令显示安装输入；当前软件与 VM 运行结果需分别确认。")


if __name__ == "__main__":
    main()
