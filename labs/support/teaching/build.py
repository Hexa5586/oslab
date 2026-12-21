#!/usr/bin/env python3
"""为课程包预先编译试跑程序。学生执行 make build 时只构建内核。"""
from pathlib import Path
import argparse
import json
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT/'labs/support/judge/host'))
sys.path.insert(0, str(ROOT/'labs/tools'))
from workload_build import audit, c_input, rust_inputs


def build(output, prefix):
    output.mkdir(parents=True, exist_ok=True)
    stage = output.parent/'build'
    c = c_input(HERE/'hello.c', 'hello-c', stage/'c', prefix)
    rust = rust_inputs(HERE/'rust/Cargo.toml', ['hello-rust'], stage/'rust', prefix)['hello-rust']
    files = c_input(HERE/'files.c', 'files', stage/'files', prefix)
    programs = [c, rust, files]
    for name in ("services", "pause", "graphics"):
        folder = stage / ("graphics-demo" if name == "graphics" else name)
        elf = folder / (name + ".elf")
        subprocess.run(["make", "-C", str(HERE), "all", "APP_NAME=" + name,
                        "BUILD_DIR=" + str(folder), "RISCV_PREFIX=" + prefix], check=True)
        audit(elf)
        programs.append(elf)
    # 实验九还没有 shell。给试跑入口提供与镜像中相同的三个带参程序。
    for name in ("ls", "stat", "mv"):
        folder = stage / name
        subprocess.run(["make", "-C", str(ROOT / "user/c/apps" / name), "all",
                        "BUILD_DIR=" + str(folder), "RISCV_PREFIX=" + prefix], check=True)
        audit(folder / (name + ".elf"))
        programs.append(folder / (name + ".elf"))
    play = stage/'play/play.elf'
    for name in ('play', 'install-play'):
        elf = stage/name/(name+'.elf')
        subprocess.run(['make', '-C', str(HERE/'playground'), 'all', 'APP_NAME='+name,
                        'BUILD_DIR='+str(elf.parent), 'PLAY_ELF='+str(play),
                        'RISCV_PREFIX='+prefix], check=True)
        audit(elf)
        programs.append(elf)
    for path in programs:
        shutil.copyfile(path, output/path.name)
    data = {'schema_version': 1, 'kind': 'normal-teaching-inputs',
            'elves': {path.name: path.name for path in programs},
            'output': {'hello-c.elf': 'Hello, world! 来自 C 用户程序\n',
                       'hello-rust.elf': 'Hello, world! 来自 Rust 用户程序\n'},
            'services_modes': ['heap', 'yield', 'timer', 'sleep', 'read', 'mq-fifo', 'mq-recv', 'mq-send'],
            'files_created': {'notes': 'Hello from MiniFS!\n'},
            'exit_status': 0}
    (output/'hello.json').write_text(json.dumps(data, ensure_ascii=False, indent=2)+'\n')
    print('试跑程序已编译。要运行 hello，内核还需要能装载 ELF、处理 write 和 exit。')
    return data


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=HERE/'artifacts')
    parser.add_argument('--riscv-prefix', default='riscv64-unknown-elf-')
    args = parser.parse_args()
    build(args.output.resolve(), args.riscv_prefix)
