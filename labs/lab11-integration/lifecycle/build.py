"""生命周期课程数据、双语言真实用户负载与普通S入口。"""
from pathlib import Path
import sys,subprocess,importlib.util
ROOT=Path(__file__).resolve().parents[3]
HERE=Path(__file__).resolve().parent
GROUP=ROOT/'labs/lab11-integration/lifecycle'
for path in (ROOT/'labs/support/judge/host',ROOT/'labs/tools',ROOT):sys.path.insert(0,str(path))
from workload_build import c_input,rust_inputs,image
from json_output import save
spec=importlib.util.spec_from_file_location('lifecycle_common',HERE.parent/'common/build.py')
common=importlib.util.module_from_spec(spec);spec.loader.exec_module(common)
def symbol(elf,prefix):
    lines=subprocess.check_output([prefix+'nm',str(elf)],text=True).splitlines()
    return next(int(line.split()[0],16)for line in lines if line.split()[-1]=='oslab_lifecycle_result')
def build(out,prefix):
    out.mkdir(parents=True,exist_ok=True)
    owner=c_input(HERE/'lifecycle.c','lifecycle-c-owner',out/'c',prefix)
    child=c_input(HERE/'child.c','lifecycle-c-child',out/'c',prefix)
    trap=c_input(HERE/'trap.S','lifecycle-trap',out/'trap',prefix,start=False)
    capacity=c_input(HERE/'capacity.c','lifecycle-capacity',out/'capacity',prefix)
    rust=rust_inputs(HERE/'rust/Cargo.toml',['lifecycle-rust-owner','lifecycle-rust-child'],out/'rust',prefix)
    files={'lifecycle-c-owner':owner,'lifecycle-c-child':child,**rust,'lifecycle-trap':trap,'lifecycle-capacity':capacity}
    disk=image(out/'ramdisk.img',files)
    (out/'scenario.h').write_text('#define IMAGE_BYTES '+str(disk.stat().st_size)+'\nstatic const uint64_t owner_va[]={'+','.join(str(symbol(p,prefix))+'ULL'for p in (owner,rust['lifecycle-rust-owner']))+'};\nstatic const uint64_t child_va[]={'+','.join(str(symbol(p,prefix))+'ULL'for p in (child,rust['lifecycle-rust-child']))+'};\n')
    obj=common.driver(HERE/'driver.c',out,prefix)
    names=['repeated_spawn','early_exit','delete_cancel','owner_exit','resource_baseline']
    entries=['oslab_judge_lab_11_group_lifecycle_testcase']+['oslab_judge_lab_11_case_lifecycle_'+n+'_testcase'for n in names]
    save(out/'inputs.json',{'runtime':'NOT_RUN','image':str(disk),'elves':{k:str(v)for k,v in files.items()},'support_objects':[str(obj)],'entry_symbols':entries})
    return disk
