"""在内核构建目录生成带一个自选应用的镜像，课程原件只读。"""
from pathlib import Path
import subprocess

from tools.minifs.image import Capacity, parse_image
from tools.minifs.mkfs import InputFile, MkfsPlan, build_image, read_layout

ROOT = Path(__file__).resolve().parents[2]
# 构建参数 -> (源码所在的语言目录、镜像内的文件名、第一次运行的命令)
EXAMPLES = {"c": ("c", "myapp", "myapp SDU"),
            "rust": ("rust", "myapp", "myapp SDU"),
            "lamps": ("c", "lamps", "lamps")}


def insert_app(original: bytes, capacity: Capacity, name: str, data: bytes) -> bytes:
    """追加到最后一个空的普通槽。已有文件的位置、容量和字节都保持不变。"""
    if not data or len(data) > capacity.slot_size:
        raise ValueError(f"{name}.elf 需要 1 到 {capacity.slot_size} 字节，实际 {len(data)}")
    image = parse_image(original, capacity=capacity)
    encoded = name.encode("ascii")
    if any(item.name == encoded for item in image.records):
        raise ValueError(f"课程镜像已经包含 {name}，不能覆盖")
    # 保留低编号的空槽给课堂练习和 install-play。
    used = {item.index for item in image.records}
    slot = next((i for i in reversed(range(capacity.entry_count))
                 if i not in used and capacity.sizes[i] == capacity.slot_size), None)
    if slot is None:
        raise ValueError("课程镜像没有可用的普通槽")
    files = tuple(InputFile(r.name, image.read_file(r.name), r.index) for r in image.records)
    return build_image(MkfsPlan(capacity, files + (InputFile(encoded, data, slot),)))


def with_app(original: Path, output: Path, option: str) -> Path:
    """从源码构建应用，只把成功生成的镜像交给本次内核链接。"""
    if option not in EXAMPLES:
        raise ValueError("make build 的 app 参数可选 c、rust 或 lamps")
    language, name, command = EXAMPLES[option]
    source = ROOT / "user" / language / "apps" / name
    folder = output.resolve() / name / language
    subprocess.run(["make", "--no-print-directory", "-s", "-C", str(source),
                    "all", f"BUILD_DIR={folder}"], check=True)
    data = (folder / f"{name}.elf").read_bytes()
    capacity, _ = read_layout(ROOT / "tools/minifs/manifests/base-production.toml")
    result = folder / "ramdisk.img"
    result.write_bytes(insert_app(original.read_bytes(), capacity, name, data))
    print(f"已装入 {name}（{language}，{len(data)} 字节）。进入 shell 后输入 {command}。", flush=True)
    return result
