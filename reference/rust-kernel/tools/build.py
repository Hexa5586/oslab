#!/usr/bin/env python3
"""本工程 RV64 构建入口：完整固定资源 → 探测链接 → 真实页表描述符 → 正式链接。"""
from __future__ import annotations
import argparse
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import tomllib
from page_table import generate, generate_placeholder, mappings, read_elf

from course_paths_bootstrap import paths

PROJECT = Path(__file__).resolve().parents[1]
RESOURCE_DIR = paths.resources
TARGET = 'riscv64imac-unknown-none-elf'
# 固定课程 Rust 工具链与裸机目标，避免使用宿主 ABI 或自动追随新版本。
TOOLCHAIN = 'nightly-2026-09-01'



def load_course_resources(args, language: str) -> None:
    """读取完整课程产物的实际对象与输入，核对固定槽容量；评判范围不筛选链接对象。"""
    directory = RESOURCE_DIR
    manifest = directory / 'link.json'
    if not manifest.is_file():
        raise ValueError(f'课程预编译资源缺失：{manifest}')
    data = json.loads(manifest.read_text())
    if data.get('schema_version') != 1 or data.get('kind') != 'complete-course-resources':
        raise ValueError('expected complete fixed course resource manifest')
    args.public_test_objects = [(directory / value).resolve(strict=True) for value in data['objects'][language]]
    # 辅助串口只有预编译TX对象；每个工程独立持有，不能从另一语言工程取库。
    # 完整资源清单保留对象槽位，链接时使用本工程随包提供的同一版本对象。
    args.public_test_objects = [
        (PROJECT / 'lib/judge/diagnostic-uart.o').resolve(strict=True)
        if value.name.endswith('diagnostic-uart.o') else value
        for value in args.public_test_objects
    ]
    args.ramdisk = (directory / data['ramdisk']).resolve(strict=True)
    if os.environ.get("OSLAB_APP"):
        # 只有本次明确选了自制程序才重打包，run 和 judge 都使用这次链接的内核。
        sys.path.insert(0, str(paths.root))
        from tools.minifs.student_app import with_app
        args.ramdisk = with_app(args.ramdisk, args.build_dir, os.environ["OSLAB_APP"])
    args.testcase_elf = (directory / data['input_index']).resolve(strict=True)
    if args.ramdisk.stat().st_size > 36*1024*1024 or args.testcase_elf.stat().st_size > 8*1024*1024:
        raise ValueError('complete resources exceed fixed slots')
    if os.environ.get('V') == '1':
        print(f'课程资源清单：{manifest}', flush=True)


def run(argv, **kwargs):
    """终端默认保留编译器诊断，make build V=1 另显示完整命令。"""
    command = list(map(str, argv))
    if os.environ.get('V') == '1':
        print('+ ' + shlex.join(command), flush=True)
    try:
        return subprocess.run(command, cwd=PROJECT, check=True, **kwargs)
    except subprocess.CalledProcessError as exc:
        # 链接命令可能有几千字符。不要把上面的具体错误挤出屏幕。
        raise ValueError(f'{command[0]} 退出码为 {exc.returncode}，请看上方诊断。') from exc


def build(args):
    """编译本工程代码并直接链接全部课程资源。

    probe 先使用等长占位描述符；读取其真实 PT_LOAD 后生成正式映射，再链接一次。
    两次映射必须一致，验证和反汇编成功后才原子更新 BUILD_DIR/kernel.elf 与 KERNEL。
    这只证明构建成功，空框架仍由学生在 oslab_main 实现内核功能。
    """
    out = args.build_dir.resolve()
    print(f"编译 Rust 内核  {args.manifest_path.resolve()}", flush=True)
    objects = out / 'obj'
    objects.mkdir(parents=True, exist_ok=True)
    cc, ld = args.riscv_prefix+'gcc', args.riscv_prefix+'ld'
    # 裸机 RV64/LP64；汇编开启 CPP 仅用于资源路径宏，不借助宿主运行时。
    assembly_flags = ['-c', '-x', 'assembler-with-cpp', '-march=rv64imac_zicsr',
                      '-mabi=lp64', '-mcmodel=medany', '-fno-pic', '-fno-pie']
    resource_flags = []
    for name in ('ramdisk', 'testcase_elf'):
        value = getattr(args, name)
        if value:
            # JSON 字符串引号可直接用于汇编 .incbin，保留路径中的空格等字符。
            resource_flags.append(f'-DOSLAB_{name.upper()}_PATH={json.dumps(str(value.resolve()))}')
    run([cc, *assembly_flags, *resource_flags, PROJECT/'boot/start.S', '-o', objects/'start.o'])
    placeholder_source = out/'page_table_placeholder.S'
    generate_placeholder(placeholder_source)
    run([cc, *assembly_flags, placeholder_source, '-o', objects/'page_table_placeholder.o'])
    run([cc, '-c', '-std=c11', '-O2', '-ffreestanding', '-fno-builtin', '-fno-common',
         '-fno-pic', '-fno-pie', '-fno-stack-protector', '-fno-asynchronous-unwind-tables',
         '-fno-unwind-tables', '-fno-ident', '-mno-relax', '-march=rv64imac_zicsr',
         '-mabi=lp64', '-mcmodel=medany', '-Wall', '-Wextra', '-Werror', '-Wconversion',
         '-Wshadow', '-Wstrict-prototypes', '-Wmissing-prototypes', '-pedantic',
         PROJECT/'lib/heap/core/heap.c', '-o', objects/'heap.o'])
    # offline/locked 使用工程中已固定的本地依赖，编译出的 staticlib 再参与本工程链接。
    cargo_env = {**os.environ, 'CARGO_TARGET_DIR': str(out/'cargo-target'),
                 'OSLAB_TEACHING_DIR': str(paths.teaching)}
    verbosity = [] if os.environ.get('V') == '1' else ['--quiet']
    run([args.cargo, '+'+TOOLCHAIN, 'build', *verbosity, '--offline', '--locked', '--release',
         '--target', TARGET, '--manifest-path', args.manifest_path.resolve()], env=cargo_env)
    manifest = tomllib.loads(args.manifest_path.resolve().read_text())
    crate_name = manifest.get('lib', {}).get('name', manifest['package']['name'].replace('-', '_'))
    archive = out/'cargo-target'/TARGET/'release'/f'lib{crate_name}.a'
    # Rust staticlib 通常不提取空入口未调用的库成员；显式保留已提供的 SBI ABI
    # 和编译器全局分配器适配，使最终 ELF 在学生调用前就具有真实基础库。
    symbols = run([args.riscv_prefix+'nm', '--defined-only', archive], text=True, stdout=subprocess.PIPE).stdout
    allocator_symbols = [line.split()[-1] for line in symbols.splitlines()
                         if len(line.split()) >= 3 and line.split()[-2] == 'T'
                         and line.split()[-1].endswith(('___rust_alloc', '___rust_dealloc', '___rust_realloc', '___rust_alloc_zeroed', '___rust_alloc_error_handler'))]
    supplied_symbols = allocator_symbols + [
        'oslab_sbi_base_get_spec_version', 'oslab_sbi_base_get_impl_id',
        'oslab_sbi_base_get_impl_version', 'oslab_sbi_base_probe_extension',
        'oslab_sbi_base_get_mvendorid', 'oslab_sbi_base_get_marchid',
        'oslab_sbi_base_get_mimpid', 'oslab_sbi_time_set_timer', 'oslab_sbi_system_reset',
    ]
    common = [objects/f'{name}.o' for name in ('start', 'heap')]
    common += args.public_test_objects

    def link(elf, map_path, descriptors):
        """保持相同公共对象和链接参数，只替换等长描述符；Rust staticlib 在对象之后参与解析。"""
        run([ld, '-m', 'elf64lriscv', '--no-relax', '--build-id=none',
             '-z', 'max-page-size=0x1000', '-T', PROJECT/'kernel.ld', '-Map='+str(map_path),
             '-o', elf, *['--undefined='+symbol for symbol in supplied_symbols], *common, descriptors, archive])

    # 固定完整课程对象不变；两次链接仅将占位描述符替换为真实映射。
    print('链接 RV64 内核，生成并核对启动页表。', flush=True)
    probe = out/'kernel-probe.elf'
    link(probe, out/'kernel-probe.map', objects/'page_table_placeholder.o')
    mapping = out/'page_table_map.S'
    planned = generate(probe, PROJECT/'config/boot_layout.toml', mapping)
    run([cc, *assembly_flags, mapping, '-o', objects/'page_table_map.o'])
    elf = out/'kernel-link.elf'
    link(elf, out/'kernel.map', objects/'page_table_map.o')
    layout = tomllib.loads((PROJECT/'config/boot_layout.toml').read_text())
    if planned != mappings(read_elf(elf), layout):
        raise ValueError('probe and final boot mappings disagree')
    with (out/'kernel.dis').open('w') as stream:
        run([args.riscv_prefix+'objdump', '-d', '-M', 'no-aliases,numeric', elf], stdout=stream)
    destination = args.kernel.resolve()
    # 先更新运行文件，最后原子发布本地产物。两者同路径时只写一次。
    for target in dict.fromkeys((destination, out / 'kernel.elf')):
        target.parent.mkdir(parents=True, exist_ok=True)
        descriptor, temporary = tempfile.mkstemp(prefix='.kernel-', suffix='.elf', dir=target.parent)
        os.close(descriptor)
        try:
            shutil.copyfile(elf, temporary)
            os.replace(temporary, target)
        finally:
            Path(temporary).unlink(missing_ok=True)
    elf.unlink()
    print(f'内核已构建：{out / "kernel.elf"}\n运行产物：{destination}', flush=True)
    return 0


def main():
    """解析构建位置和工具参数，先读取完整资源，再执行构建并如实返回失败。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=Path('build'))
    parser.add_argument('--manifest-path', type=Path, default=PROJECT/'Cargo.toml')
    parser.add_argument('--kernel', type=Path, default=Path('/tmp/oslab/kernel.elf'))
    parser.add_argument('--riscv-prefix', default='riscv64-unknown-elf-')
    parser.add_argument('--cargo', default='cargo')
    args = parser.parse_args()
    try:
        # 启动前要核对这份本地产物。先撤下它，构建报错或中断时就不能误用旧内核。
        (args.build_dir / 'kernel.elf').unlink(missing_ok=True)
        load_course_resources(args, 'reference')
        return build(args)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(2, f'构建失败：{error}\n')

if __name__ == '__main__':
    raise SystemExit(main())
