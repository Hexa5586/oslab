"""每项文件操作使用一份无参用户程序。只有多轮测试需要改动 ELF 中的阶段号。"""
from pathlib import Path
import struct
import subprocess
import sys

from course_catalog import catalog
from tools.minifs import Capacity, parse_image
from tools.minifs.mkfs import InputFile, MkfsPlan, build_image
from workload_build import c_input, image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from build_common import build_driver


def full_directory(elf: Path) -> bytes:
    # 第 2 号槽是普通槽的两倍。空着也不能拿来创建普通文件。
    size = 81920
    capacity = Capacity(9, size, (size, size, 2 * size) + (size,) * 6)
    files = (InputFile(b"seed", b"abc"), InputFile(b"workload.elf", elf.read_bytes()))
    raw = build_image(MkfsPlan(capacity, files))
    parse_image(raw, capacity=capacity)
    return raw


def stage_offset(path, prefix):
    """把程序中 8 字节的阶段号定位到 ELF 文件内的实际数据。"""
    data = path.read_bytes()
    symbols = subprocess.check_output([prefix + "nm", "--defined-only", str(path)], text=True)
    address = next(int(words[0], 16) for line in symbols.splitlines()
                   if len(words := line.split()) == 3 and words[2] == "oslab_minifs_case_stage")
    header = struct.unpack_from("<16sHHIQQQIHHHHHH", data)
    for i in range(header[10]):
        pos = header[5] + i * header[9]
        kind, _, offset, va, _, filesz, _, _ = struct.unpack_from("<II6Q", data, pos)
        if kind == 1 and va <= address and address + 8 <= va + filesz:
            return offset + address - va
    raise ValueError(f"{path} 的阶段号不在 ELF 的可加载数据里")


def build(out: Path, prefix: str):
    out.mkdir(parents=True, exist_ok=True)
    rows = catalog(HERE)
    images, offsets = {}, {}
    for row in rows:
        name = row["id"]
        elf = c_input(HERE / "workload.c", "workload-" + name, out / name, prefix,
                      defines=[f'-DOSLAB_MINIFS_CASE="{name}"'])
        path = out / (name + ".img")
        if name == "capacity":
            path.write_bytes(full_directory(elf))
        else:
            image(path, {"seed": b"abc", "workload.elf": elf})
        images[name] = path
        offsets[name] = stage_offset(elf, prefix)
    build_driver(HERE, out, prefix, rows, images, lambda row: str(offsets[row["id"]]) + "ULL",
                 [("minifs-driver", "driver.c"), ("core-judge", "../judge.c")])
    return images
