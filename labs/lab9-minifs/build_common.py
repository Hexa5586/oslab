"""把实验九的用例登记、输入镜像和公开调用函数对应起来。"""
import json
from pathlib import Path
import subprocess

from json_output import save

ROOT = Path(__file__).resolve().parents[2]


def build_driver(group, out, prefix, rows, images, extra, sources):
    # 各用例独占一个镜像。调用时还会将它复制到可写的内核内存里。
    if len({path.stat().st_ino for path in images.values()}) != len(rows):
        raise ValueError("每个用例需要独立的 MiniFS 镜像")
    table = ["static const struct core_case cases[] = {"]
    entries = []
    for i, row in enumerate(rows):
        path = images[row["id"]]
        logical = f"{row['group_name']}/inputs/{path.name}"
        fields = [json.dumps(v, ensure_ascii=False) for v in (row["id"], row["name"], logical)]
        fields += [str(path.stat().st_size) + "ULL", extra(row)]
        table.append("    {" + ", ".join(fields) + "},")
        entries.append(f"X({i}, {row['entry']})")
    table.extend(["};", "#define OSLAB_MINIFS_ENTRIES(X) " + " ".join(entries)])
    (out / "cases.h").write_text("\n".join(table) + "\n")

    objects = []
    for name, source in sources:
        target = out / (name + ".o")
        subprocess.run([
            prefix + "gcc", "-std=c11", "-O2", "-ffreestanding", "-fno-builtin",
            "-fno-pic", "-fno-pie", "-ffunction-sections", "-fdata-sections",
            "-march=rv64imac_zicsr", "-mabi=lp64", "-mcmodel=medany", "-mno-relax",
            "-Wall", "-Wextra", "-Werror",
            "-I" + str(ROOT / "kernel/c-kernel/include"), "-I" + str(out),
            "-I" + str(ROOT / "labs/support/course-resources"),
            "-c", str(group / source), "-o", str(target),
        ], check=True)
        objects.append(str(target))
    save(out / "inputs.json", {
        "runtime": "NOT_RUN",
        "images": {k: str(v) for k, v in images.items()},
        "support_objects": objects,
    })
