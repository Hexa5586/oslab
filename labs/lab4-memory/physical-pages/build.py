from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[3]
GROUP=ROOT/"labs/lab4-memory/physical-pages"
sys.path.insert(0,str(GROUP))
sys.path.insert(0,str(ROOT/"labs/support/judge/host"))
sys.path.insert(0,str(ROOT/"labs/tools"))
sys.path.insert(0,str(ROOT))
from pathlib import Path

import json, os, subprocess

from workload_build import ROOT, ARCH, image

from course_catalog import catalog

from json_output import save

HERE=Path(__file__).resolve().parent

def command(argv,out,*,env=None):
    argv=[str(v)for v in argv];out.mkdir(parents=True,exist_ok=True)
    index=len(list(out.glob("*.process.json")))
    with (out/f"{index:02}.stdout").open("xb")as stdout,(out/f"{index:02}.stderr").open("xb")as stderr:
        process=subprocess.run(argv,env=env,stdin=subprocess.DEVNULL,stdout=stdout,stderr=stderr)
    code=process.returncode
    record={"argv":argv,"exit_code":code}
    save(out/f"{index:02}.process.json",record)
    with (out/"commands.jsonl").open("a")as stream:stream.write(json.dumps(record)+"\n")
    if code:raise subprocess.CalledProcessError(code,argv)

def build(out,prefix):
    out=out.resolve();out.mkdir(parents=True,exist_ok=True)
    if (out/"inputs.json").exists():raise ValueError("complete inputs exist; explicitly reuse --inputs")
    source=__import__('course_catalog').load()['platform']
    start=source['free_start'];end=source['ram_end'];count=(end-start)//source['page_size']
    if count!=(end-start)//4096:raise ValueError("公开库存页数与区间不一致")
    (out/"layout.h").write_text(f"#define OSLAB_PHYS_INVENTORY_PAGES {count}u\n#define OSLAB_PHYS_START {start}ull\n#define OSLAB_PHYS_END {end}ull\n")
    layout=out/"layout.rs";layout.write_text(f"const INVENTORY_PAGES:usize={count};\nconst START:u64={start};\nconst END:u64={end};\n")
    flags=[*ARCH,"-std=c11","-O2","-ffreestanding","-fno-builtin","-fno-pic","-fno-pie","-fno-stack-protector",
           "-ffunction-sections","-fdata-sections","-fno-asynchronous-unwind-tables","-fno-ident","-g0","-Wall","-Wextra","-Werror"]
    c=out/"physical-c.o";rust=out/"physical-rust.o"
    command([prefix+"gcc",*flags,"-I"+str(out),"-I"+str(ROOT/"labs/support/judge"),"-c",HERE/"input/adapter.c","-o",c],out/"commands")
    env={**os.environ,"OSLAB_PHYS_INPUT_LAYOUT_RS":str(layout)}
    command(["rustup","run","nightly-2026-09-01","rustc","--edition=2024","--crate-type=lib","--emit=obj",
             "--target","riscv64imac-unknown-none-elf","-C","opt-level=2","-C","panic=abort","-C","relocation-model=static",
             "-C","code-model=medium","-D","warnings",HERE/"input/adapter.rs","-o",rust],out/"commands",env=env)
    entry=out/"lab4-entry.o"
    command([prefix+"gcc",*flags,"-I"+str(ROOT/"labs/support/judge"),"-c",HERE/"input/lab4.c","-o",entry],out/"commands")
    carrier=image(out/"request.img",{})
    manifest={"schema_version":1,"producer":"normal-physical-native-inputs","runtime":"NOT_RUN",
        "objects":{"C":str(c),"Rust":str(rust),"entry":str(entry)},
        "image":str(carrier),"inventory_pages":count,"reservation_source":"labs/catalog.toml#platform",
        "case_ids":[row["id"]for row in catalog(GROUP)],"entry_symbols":["oslab_judge_lab_4_testcase","oslab_judge_lab_4_group_physical_pages_testcase",*["oslab_judge_lab_4_case_"+slug+"_testcase" for slug in ("phys_unique","phys_exhaustion","phys_reuse","phys_reservations")]],"required_symbols":["oslab_page_alloc","oslab_page_free"]}
    save(out/"inputs.json",manifest);return manifest
