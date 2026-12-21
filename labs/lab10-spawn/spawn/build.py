from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[3]
GROUP=ROOT/"labs/lab10-spawn/spawn"
sys.path.insert(0,str(GROUP))
sys.path.insert(0,str(ROOT/"labs/support/judge/host"))
sys.path.insert(0,str(ROOT/"labs/tools"))
sys.path.insert(0,str(ROOT))
from pathlib import Path

from workload_build import c_input, rust_inputs, image

from json_output import save

HERE=Path(__file__).resolve().parent

def build(out,prefix):
    out.mkdir(parents=True,exist_ok=True)
    elves={"spawn-c":c_input(HERE/"c/cycle.c","spawn-c-cycle",out/"c",prefix),
           "spawn-c-child":c_input(HERE/"c/child.c","spawn-c-child",out/"c",prefix),
           "spawn-c-owner":c_input(HERE/"c/owner.c","spawn-c-owner",out/"c",prefix)}
    rust=rust_inputs(HERE/"rust/Cargo.toml",["spawn-rust-cycle","spawn-rust-child","spawn-rust-owner"],out/"rust",prefix,features="rv64")
    elves.update({"spawn-rust":rust["spawn-rust-cycle"],"spawn-rust-child":rust["spawn-rust-child"],"spawn-rust-owner":rust["spawn-rust-owner"]})
    elves={name:elves[name] for name in ["spawn-c","spawn-rust","spawn-c-child","spawn-c-owner","spawn-rust-child","spawn-rust-owner"]}
    path=image(out/"ramdisk.img",elves)
    sys.path.insert(0,str(HERE.parent/"common"))
    import app_case_build
    direct=app_case_build.build("spawn",out,prefix,elves,{"c":path,"rust":path})
    save(out/"inputs.json",{**direct,"runtime":"NOT_RUN","image":str(path),"elves":{k:str(v) for k,v in elves.items()}})
    return {"image":path}
