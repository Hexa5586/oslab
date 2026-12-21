"""编译实验二练习，分别读取C/Rust框架本地平台声明。"""
from pathlib import Path
import json
import shutil
import subprocess
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
def build(output: Path, prefix: str):
    output.mkdir(parents=True, exist_ok=True)
    commands = []
    def run(argv):
        words = [str(value) for value in argv]
        commands.append(words)
        subprocess.run(words, check=True)
    objects = []
    flags = ['-std=c11', '-O2', '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-pie',
             '-fno-stack-protector', '-fno-ident', '-ffunction-sections', '-fdata-sections',
             '-mcmodel=medany', '-mno-relax', '-march=rv64imac_zicsr_zifencei', '-mabi=lp64',
             '-Wall', '-Wextra', '-Werror', '-I'+str(ROOT/'kernel/c-kernel/include')]
    for name in ['platform-practice', 'platform-c']:
        obj = output/(name+'.o')
        run([prefix+'gcc', *flags, '-c', HERE/(name+'.c'), '-o', obj])
        objects.append(obj)
    rust = output/'platform-rust.o'
    # 固定课程工具链与框架一致；目标core由环境预装，不从网络下载。
    run(['rustup','run','nightly-2026-09-01','rustc','--edition=2021','--crate-type=lib',
         '--target=riscv64imac-unknown-none-elf','--emit=obj','-C','opt-level=2',
         '-C','panic=abort','-C','relocation-model=static','-C','code-model=medium',
         HERE/'platform-rust.rs','-o',rust])
    objects.append(rust)
    manifest = {'schema_version':1,'group':'lab2-foundations/platform','purpose':'practice',
                'objects':{path.stem:str(path.resolve()) for path in objects},
                'entry_symbols':['oslab_judge_lab_2_group_platform_testcase',
                    'oslab_judge_lab_2_case_platform_constants_testcase',
                    'oslab_judge_lab_2_case_platform_boundaries_testcase',
                    'oslab_judge_lab_2_case_platform_reservations_testcase'],
                'required_symbols':[],'runtime':'NOT_RUN'}
    (output/'inputs.json').write_text(json.dumps(manifest,indent=2)+'\n')
    (output/'build.argv.json').write_text(json.dumps(commands,indent=2)+'\n')
    return output/'inputs.json'
