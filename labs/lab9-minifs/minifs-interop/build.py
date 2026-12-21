from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[3]
GROUP=ROOT/"labs/lab9-minifs/minifs-interop"
sys.path.insert(0,str(GROUP))
sys.path.insert(0,str(ROOT/"labs/support/judge/host"))
sys.path.insert(0,str(ROOT/"labs/tools"))
sys.path.insert(0,str(ROOT))
from pathlib import Path

from workload_build import rust_inputs, image

from json_output import save

HERE=Path(__file__).resolve().parent

def build(out,prefix):
    elves=rust_inputs(HERE/"Cargo.toml",["minifs-rust-workload"],out,prefix)
    path=image(out/"rust-workload.img",{"seed":b"abc","minifs-rust":elves['minifs-rust-workload']})
    save(out/"inputs.json",{"runtime":"NOT_RUN","image":str(path)})
    return path
