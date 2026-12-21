"""共用一个无外部依赖的用户程序。每项执行前复制小镜像，内核不必启动 shell。"""
import json
from pathlib import Path
import subprocess

from course_catalog import catalog
from json_output import save
from tools.minifs import Capacity, parse_image
from tools.minifs.mkfs import InputFile, MkfsPlan, build_image
from workload_build import ARCH, c_input, run

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def build(out: Path, prefix: str):
    out.mkdir(parents=True, exist_ok=True)
    # 特意给 seed 一个大槽。删掉再按普通槽创建会改变它的位置或容量。
    capacity = Capacity(5, 4096, (8192, 4096, 4096, 4096, 4096))
    files = (InputFile(b"seed", b"abc", 0),
             InputFile(b"0123456789abcdef" * 3, b"", 2),
             InputFile(b"Notes", b"Hi", 3))
    sparse, empty = out / "sparse.img", out / "empty.img"
    for path, entries in ((sparse, files), (empty, ())):
        raw = build_image(MkfsPlan(capacity, entries))
        parse_image(raw, capacity=capacity)
        path.write_bytes(raw)

    elf = c_input(HERE / "workload.c", "extensions", out, prefix)
    symbols = subprocess.check_output([prefix + "nm", "--defined-only", elf], text=True)
    address = next(int(words[0], 16) for line in symbols.splitlines()
                   if len(words := line.split()) == 3 and words[2] == "oslab_extension_result")

    # 记录的含义和预期取自目录。未挂载的操作另起用户任务，单独取回数据。
    def facts(row, key):
        names = [check["id"] for check in row["checks"] if check["id"].startswith(key + ".")
                 and check["id"] != "detached.finished"]
        return "{%d, {%s}}" % (len(names), ", ".join(map(json.dumps, names)) or "0")

    table = [f"#define RESULT_ADDRESS {address}ULL",
             f"#define ELF_BYTES {elf.stat().st_size}",
             f"#define IMAGE_BYTES {sparse.stat().st_size}",
             "static const struct extension_case cases[] = {"]
    entries = []
    for index, row in enumerate(catalog(HERE)):
        fields = [json.dumps(row[key], ensure_ascii=False) for key in ("id", "name")]
        fields.extend([facts(row, "user"), facts(row, "detached")])
        table.append("    {" + ", ".join(fields) + "},")
        entries.append(f"X({index}, {row['entry']})")
    table.extend(["};", "#define EXTENSION_ENTRIES(X) " + " ".join(entries)])
    (out / "cases.h").write_text("\n".join(table) + "\n")

    driver = out / "extensions-driver.o"
    run([prefix + "gcc", *ARCH, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin",
         "-fno-pic", "-fno-pie", "-fno-stack-protector", "-ffunction-sections",
         "-fdata-sections", "-Wall", "-Wextra", "-Werror", "-I" + str(out),
         "-I" + str(ROOT / "kernel/c-kernel/include"),
         "-c", HERE / "driver.c", "-o", driver], out)
    save(out / "inputs.json", {"runtime": "NOT_RUN", "image": str(sparse),
                              "files": [str(empty), str(elf)], "support_objects": [str(driver)]})
