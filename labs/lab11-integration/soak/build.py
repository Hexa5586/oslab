"""构建公开长时用户输入与普通S控制器；不构建被测内核。"""
from pathlib import Path
import sys, json, subprocess, importlib.util
ROOT=Path(__file__).resolve().parents[3]
HERE=Path(__file__).resolve().parent
GROUP=ROOT/'labs/lab11-integration/soak'
for path in (ROOT/'labs/support/judge/host',ROOT/'labs/tools',ROOT):sys.path.insert(0,str(path))
from workload_build import c_input,rust_inputs,applications,image
from json_output import save
spec=importlib.util.spec_from_file_location('soak_common',HERE.parent/'common/build.py')
common=importlib.util.module_from_spec(spec);spec.loader.exec_module(common)
def symbol(elf,prefix):
    lines=subprocess.check_output([prefix+'nm',str(elf)],text=True).splitlines()
    return next(int(line.split()[0],16)for line in lines if line.split()[-1]=='oslab_soak_result')
def build(out,prefix):
    out=out.resolve();out.mkdir(parents=True,exist_ok=True)
    data=__import__('course_catalog').scenario(GROUP);cycles=data['limits']['spawn_exit_cycles_per_owner_run']
    if cycles!=256 or data['limits']['owner_runs_per_language']!=4:raise ValueError('公开长时强度必须8×256=2048')
    apps=applications(out/'apps',prefix)
    shell,address=common.shell(out/'shell',prefix);apps['shell']=shell
    elves={'soak-c':c_input(HERE/'soak_owner.c','soak-c',out/'c',prefix,defines=[f'-DSOAK_CYCLES={cycles}']),
           'soak-c-child':c_input(HERE/'soak_child.c','soak-c-child',out/'c',prefix)}
    rust=rust_inputs(HERE/'rust/Cargo.toml',['soak-r','soak-r-child'],out/'rust',prefix,env_extra={'SOAK_CYCLES':str(cycles)})
    elves.update(rust);disk=image(out/'ramdisk.img',{**apps,**elves})
    capacity=c_input(HERE/'capacity.c','capacity',out/'capacity',prefix)
    (out/'scenario.h').write_text('#define IMAGE_BYTES '+str(disk.stat().st_size)+'\n#define SHELL_RESULT_VA '+str(address)+'ULL\n#define SOAK_CYCLES 256\nstatic const uint64_t owner_va[]={'+','.join(str(symbol(p,prefix))+'ULL'for p in (elves['soak-c'],elves['soak-r']))+'};\n')
    obj=common.driver(HERE/'driver.c',out,prefix)
    names=['exhaustion_rollback_and_recovery','repeated_c','repeated_rust','missing_entry_recovery','same_run_resource_baseline']
    entries=['oslab_judge_lab_11_group_soak_testcase']+['oslab_judge_lab_11_case_soak_'+n+'_testcase'for n in names]
    save(out/'inputs.json',{'runtime':'NOT_RUN','image':str(disk),'cycles_per_owner':256,'owners':8,'child_completions':2048,
      'elves':{**{n:str(p)for n,p in elves.items()},'capacity':str(capacity)},'support_objects':[str(obj)],'entry_symbols':entries})
    return {'image':disk,'manifest':data}
