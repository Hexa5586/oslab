from __future__ import annotations
from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[3]
GROUP=ROOT/"labs/lab12-graphics/graphics-workloads"
sys.path.insert(0,str(GROUP))
sys.path.insert(0,str(ROOT/"labs/support/judge/host"))
sys.path.insert(0,str(ROOT/"labs/tools"))
sys.path.insert(0,str(ROOT))

import json

from pathlib import Path

import subprocess

import time

HERE = Path(__file__).resolve().parent

ROOT = HERE.parents[2]

from elf_check import inspect_elf

SCHEMA = "oslab.graphics.inputs.v1"

# 除 mGBA 外，各个测试用例共用正常 direct 用户程序；mGBA 按其公开 Makefile 构建。
# 每个测试用例的输入由课程调用传入，不再为宿主补跑分别生成小 ELF。
SMALL = {
    "direct": (HERE / "direct_probe.c", []),
}

OBJECTS = {"graphics-direct", "dma-direct", "virtio-gpu-direct"}

ARCH = ["-march=rv64imac_zicsr_zifencei", "-mabi=lp64", "-mcmodel=medany", "-mno-relax"]

FLAGS = [*ARCH, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
         "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
         "-ffunction-sections", "-fdata-sections", "-fno-ident", "-g0", "-Wall", "-Wextra", "-Werror"]

def save(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n")


def build_inputs(out: Path, prefix: str):
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    manifest = out / "inputs.json"
    commands = []
    logs = out / f"build-{time.time_ns()}"
    logs.mkdir()
    def run(argv):
        argv = [str(a) for a in argv]
        index = len(commands)
        with (logs / f"{index:03d}.stdout").open("wb") as stdout, (logs / f"{index:03d}.stderr").open("wb") as stderr:
            process = subprocess.run(argv, cwd=ROOT, stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr)
        commands.append(argv)
        save(logs / f"{index:03d}.process.json", {"argv": argv, "exit_code": process.returncode})
        process.check_returncode()

    cc = prefix + "gcc"
    objects = out / "objects"
    images = out / "images"
    objects.mkdir(exist_ok=True)
    images.mkdir(exist_ok=True)
    library = ROOT / "user/c/lib"
    includes = ["-I" + str(library / "graphics/include"), "-I" + str(library / "syscall/include")]
    common = []
    for name, source in [("start", ROOT / "user/c/start.S"),
                         ("graphics", library / "graphics/src/graphics.c"),
                         ("syscall", library / "syscall/src/syscall.c")]:
        obj = objects / (name + ".o")
        run([cc, *(ARCH if source.suffix == ".S" else FLAGS), *includes,
             "-DOSLAB_ENABLE_GRAPHICS_V1", "-c", source, "-o", obj])
        common.append(obj)
    image_paths = {}
    for name, (source, defines) in SMALL.items():
        obj = objects / (name + ".o")
        elf = images / (name + ".elf")
        run([cc, *FLAGS, *includes, "-DOSLAB_ENABLE_GRAPHICS_V1", *defines, "-c", source, "-o", obj])
        run([cc, *ARCH, "-nostdlib", "-nostartfiles", "-nodefaultlibs", "-static", "-no-pie",
             "-Wl,-T," + str(HERE / "linker.ld"), "-Wl,--build-id=none", "-Wl,--no-relax",
             "-Wl,--fatal-warnings", "-Wl,--orphan-handling=error", "-Wl,--gc-sections",
             "-Wl,-Map," + str(images / (name + ".map")), "-o", elf, *common, obj])
        audit = inspect_elf(elf.read_bytes())
        save(logs / (name + ".elf-check.json"), audit.__dict__)
        if not audit.ok:
            raise ValueError(f"{name}: {audit.code}: {audit.message}")
        image_paths[name] = str(elf.relative_to(out))
    mgba = out / "mgba"
    run(["make", "-j1", "-C", ROOT / "user/mgba", "all",
         "BUILD_DIR=" + str(mgba), "RISCV_PREFIX=" + prefix])
    # 正常mGBA使用--frames有限生命周期；课程包装器只记录自己真实调用的返回。
    wrapper = mgba / "obj/frame-result.o"
    run([cc, *FLAGS, *includes, "-c", HERE.parent / "mgba/frame_result.c", "-o", wrapper])
    run([cc, *ARCH, "-nostdlib", "-nostartfiles", "-nodefaultlibs", "-static", "-no-pie",
         "-Wl,-T," + str(ROOT / "user/mgba/linker.ld"), "-Wl,--defsym,OSLAB_USER_TEXT_ORIGIN=0x200000",
         "-Wl,--build-id=none", "-Wl,--no-relax", "-Wl,-z,max-page-size=0x1000", "-Wl,--fatal-warnings",
         "-Wl,--orphan-handling=error", "-Wl,--gc-sections",
         "-Wl,--wrap=oslab_graphics_display_submit", "-o", mgba / "mgba.elf",
         *sorted((mgba / "obj").rglob("*.o")), mgba / "libgcc-nodbg.a"])
    audit = inspect_elf((mgba / "mgba.elf").read_bytes())
    save(logs / "mgba.elf-check.json", audit.__dict__)
    if not audit.ok:
        raise ValueError(f"mgba: {audit.code}: {audit.message}")
    image_paths["mgba"] = "mgba/mgba.elf"
    # 地址属于课程自有ELF数据符号，不查询学生的内核/任务私有布局。
    symbols = {}
    for name, image in (("DIRECT", images / "direct.elf"), ("MGBA", mgba / "mgba.elf")):
        listing = subprocess.check_output([prefix + "nm", "-n", str(image)], text=True)
        symbols[name] = int(next(line.split()[0] for line in listing.splitlines()
                                if line.endswith(" oslab_graphics_result")), 16)
    (out / "graphics_inputs.h").write_text("".join(f"#define GRAPHICS_RESULT_{name} UINT64_C(0x{address:x})\n" for name,address in symbols.items()))
    from workload_build import image as minifs_image
    fixture=minifs_image(out/'mgba-course.img', {'course-test.gba': ROOT/'labs/lab12-graphics/graphics-workloads/artifacts/rom/course-test.gba'})
    with (out/'graphics_inputs.h').open('a') as header:
        header.write('#define GRAPHICS_MGBA_FIXTURE_BYTES '+str(fixture.stat().st_size)+'\n')
    driver = ROOT / "kernel/c-kernel/lib/virtio/gpu"
    native_includes = ["-I" + str(driver / "include"), "-I" + str(out),
                       "-I" + str(ROOT / "kernel/c-kernel/include")]
    rename = ["-Doslab_vgpu_" + operation + "=oslab_course_graphics_vgpu_" + operation for operation in ("init", "present", "shutdown")]
    native = {}
    for name, source, defines in [
        ("graphics-direct", HERE / "direct.c", []),
        ("dma-direct", HERE.parent / "dma/dma_probe.c", rename),
        ("virtio-gpu-direct", driver / "src/virtio_gpu.c", rename),
    ]:
        obj = objects / (name + ".o")
        run([cc, *FLAGS, *native_includes, *defines, "-c", source, "-o", obj])
        native[name] = str(obj.relative_to(out))
    save(manifest, {"schema": SCHEMA, "images": image_paths, "objects": native, "files": {"mgba-course": "mgba-course.img"},
                    "rom": str(ROOT / "labs/lab12-graphics/graphics-workloads/artifacts/rom/course-test.gba"),
                    "commands": str(logs.relative_to(out)), "runtime": "NOT_RUN"})
    return load_inputs(manifest)

from inputs import load_inputs
