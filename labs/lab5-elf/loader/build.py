"""准备可装载程序、损坏的 ELF 和逐项检验页权限的小程序。"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path[:0] = [str(ROOT / "labs/tools"), str(ROOT / "labs/support/judge/host"), str(HERE), str(ROOT)]

from course_catalog import catalog
from elf_inputs import permissions, positive
from json_output import save
from variants import assert_program_image_unchanged, mutate, section_poisoned, sectionless


def make_image(row, programs):
    cid = row["id"]
    if cid == "elf.load-rust":
        return programs["rust"].read_bytes()
    seed = programs["c"].read_bytes()
    if cid in ("elf.sectionless", "elf.section-poisoned"):
        modified = sectionless(seed) if cid == "elf.sectionless" else section_poisoned(seed)
        assert_program_image_unchanged(seed, modified)
        return modified
    if cid.startswith("elf.reject."):
        return mutate(seed, row["mutation"])
    return seed


def write_header(path, rows, images, probes):
    resources = "lab5-elf/loader/inputs/"
    lines = [
        "struct elf_case {const char *id, *name, *path; uint64_t bytes; unsigned rejected;};",
        "static const struct elf_case cases[] = {",
    ]
    accesses = []
    extra_rejections = []
    entries = []
    for index, row in enumerate(rows):
        cid = row["id"]
        image = images[cid]
        values = (cid, row["name"], resources + image.name)
        fields = ", ".join(json.dumps(v, ensure_ascii=False) for v in values)
        lines.append(f'  {{{fields}, {image.stat().st_size}ULL, {int(cid.startswith("elf.reject."))}}},')
        entries.append(f"X({index}, {re.sub('[^A-Za-z0-9_]', '_', cid)})")
        # 同一个用例可以用几份不同的文件，逐个检查页权限、设备地址或入口。
        for item in row["checks"]:
            check = item["id"]
            if check.startswith("protection."):
                probe = probes[check.removeprefix("protection.")]
                accesses.append(f'  {{{index}, "{check}", "{resources}probes/{probe.name}"}},')
            elif check.startswith(("reserved.", "entry.")):
                extra_rejections.append(f'  {{{index}, "{check}", "{resources}{images[check].name}"}},')
    lines.extend([
        "};",
        "struct image_probe {unsigned owner; const char *check, *path;};",
        "static const struct image_probe probes[] = {",
        *accesses,
        "};",
        "static const struct image_probe extra_rejections[] = {",
        *extra_rejections,
        "};",
        "#define OSLAB_ELF_ENTRIES(X) " + " ".join(entries),
    ])
    path.write_text("\n".join(lines) + "\n")


def build(out, prefix):
    out.mkdir(parents=True, exist_ok=True)
    programs = positive(out / "positive", prefix)
    probes = permissions(out / "probes", prefix)
    rows = catalog(HERE)
    images = {}
    for row in rows:
        cid = row["id"]
        path = out / (cid + ".elf")
        path.write_bytes(make_image(row, programs))
        images[cid] = path
        for item in row["checks"]:
            check = item["id"]
            if check.startswith(("reserved.", "entry.")):
                path = out / (check + ".elf")
                path.write_bytes(mutate(programs["c"].read_bytes(), check))
                images[check] = path
    write_header(out / "cases.h", rows, images, probes)

    objects = []
    for name, source in [("elf-loader", HERE / "driver.c"), ("elf-judge", HERE.parent / "judge.c")]:
        obj = out / (name + ".o")
        subprocess.run([
            prefix + "gcc", "-std=c11", "-O2", "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
            "-ffunction-sections", "-fdata-sections", "-march=rv64imac_zicsr", "-mabi=lp64",
            "-mcmodel=medany", "-mno-relax", "-Wall", "-Wextra", "-Werror",
            "-I" + str(ROOT / "kernel/c-kernel/include"), "-I" + str(out), "-c", str(source), "-o", str(obj)
        ], check=True)
        objects.append(str(obj))
    save(out / "inputs.json", {
        "runtime": "NOT_RUN",
        "images": {k: str(v) for k, v in images.items()},
        "support_objects": objects,
        "probes": {k: str(v) for k, v in probes.items()},
        "entry_symbols": ["oslab_judge_lab_5_group_loader_testcase"],
    })
    return images
