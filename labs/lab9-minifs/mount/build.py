"""准备一个合法的新根和 25 张各有一处错误的镜像。"""
from pathlib import Path
import sys

from course_catalog import catalog
from tools.minifs import Capacity, MiniFSError, parse_image
from tools.minifs.mkfs import InputFile, MkfsPlan, build_image
from workload_build import c_input, image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from build_common import build_driver


def corrupted(base: bytes, change: dict) -> bytes:
    result = bytearray(base)
    kind = change["kind"]
    if kind == "byte":
        result[change["offset"]] = change["value"]
    elif kind == "u32":
        result[change["offset"]:change["offset"] + 4] = change["value"].to_bytes(4, "little")
    elif kind == "copy-entry":
        source, target = change["source"], change["target"]
        result[target:target + 56] = base[source:source + 56]
    elif kind == "truncate":
        result = result[: -change["length_delta"]]
    elif kind == "append":
        result.append(change["value"])
    else:
        raise ValueError(f"未知的镜像修改方式 {kind}")
    if bytes(result) == base:
        raise ValueError(f"修改镜像后内容没有变化，请检查 {kind}")
    return bytes(result)


def replacement() -> bytes:
    # seed 位于最后一个槽。先前的文件和槽号都不能用来解释新镜像。
    capacity = Capacity(3, 4096, (8192, 4096, 12288))
    return build_image(MkfsPlan(capacity, (InputFile(b"seed", b"xyz", slot=2),)))


def build(out: Path, prefix: str):
    out.mkdir(parents=True, exist_ok=True)
    rows = catalog(HERE)
    # 在目标机里不会执行这个文件。只有镜像通过校验后，用户才可能启动它。
    elf = c_input(HERE.parent / "minifs/workload.c", "workload", out, prefix)
    base = image(out / "baseline.img", {"seed": b"abc", "workload.elf": elf}).read_bytes()
    images = {}
    for row in rows:
        path = out / (row["id"] + ".img")
        if row["expect"] == "replace-root":
            data = replacement()
            if parse_image(data).read_file("seed") != b"xyz":
                raise ValueError("换根镜像的 seed 应含有 xyz")
        else:
            change = {k.removeprefix("mutation_"): v for k, v in row.items() if k.startswith("mutation_")}
            data = corrupted(base, change)
            try:
                parse_image(data)
            except MiniFSError:
                pass
            else:
                raise ValueError(f"修改后的镜像仍然合法，请检查 {row['id']}")
        path.write_bytes(data)
        images[row["id"]] = path
    build_driver(HERE, out, prefix, rows, images, lambda row: str(int("mutation_kind" in row)),
                 [("mount-driver", "driver.c")])
    return images
