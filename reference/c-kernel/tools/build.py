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

from page_table import generate, generate_placeholder, mappings, read_elf
import tomllib

from course_paths_bootstrap import paths

PROJECT = Path(__file__).resolve().parents[1]
RESOURCE_DIR = paths.resources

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
    # 只替换辅助TX对象，不从Rust工程取实现，也不改变任何被测UART符号。
    args.public_test_objects = [
        (PROJECT / 'lib/judge/diagnostic-uart.o').resolve(strict=True)
        if value.name.endswith('diagnostic-uart.o') else value
        for value in args.public_test_objects
    ]
    args.public_test_include_dirs = [(directory / 'include').resolve(strict=True)]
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

def build(args) -> None:
    """编译本工程代码并直接链接全部课程资源。

    probe 先使用等长占位描述符；读取其真实 PT_LOAD 后生成正式映射，再链接一次。
    两次映射必须一致，验证和反汇编成功后才原子更新 BUILD_DIR/kernel.elf 与 KERNEL。
    这只证明构建成功，空框架仍由学生在 oslab_main 实现内核功能。
    """
    build_dir = args.build_dir.resolve()
    kernel = args.kernel.resolve()
    obj = build_dir / 'obj'
    obj.mkdir(parents=True, exist_ok=True)
    cc, ld, ar, objdump = (args.riscv_prefix+s for s in ('gcc', 'ld', 'ar', 'objdump'))
    architecture = ['-march=rv64imac_zicsr_zifencei', '-mabi=lp64', '-mcmodel=medany', '-mno-relax']
    # 允许暂未接入的static练习函数保留警告；其余诊断仍作为错误。
    cflags = [*architecture, '-std=c11', '-O2', '-g', '-ffreestanding', '-fno-builtin', '-fno-common', '-fno-pic', '-fno-pie', '-fno-stack-protector', '-fno-asynchronous-unwind-tables', '-fno-unwind-tables', '-fno-ident', '-ffunction-sections', '-fdata-sections', '-Wall', '-Wextra', '-Werror', '-Wno-error=unused-function', '-Wconversion', '-Wshadow', '-Wstrict-prototypes', '-Wmissing-prototypes', '-pedantic', '-I'+str(PROJECT/'include')]
    # GCC 为每个 C 源文件同时写出 .su，便于算内核栈还剩多少空间。
    cflags += ['-fstack-usage']
    cflags += ['-I' + str(PROJECT/'lib/virtio'/name/'include') for name in ('gpu', 'input')]
    cflags += ['-I' + str(path) for path in args.public_test_include_dirs]
    cflags += ['-I' + str(paths.teaching)]
    # freestanding 禁止宿主运行时假设；medany 允许启动期 PC 相对寻址，no-relax 固定交接序列。
    asflags = [*architecture, '-g', '-fno-pic', '-fno-pie', '-x', 'assembler-with-cpp']
    print(f"编译 C 内核  {args.source_dir.resolve()}", flush=True)
    objects = []

    def compile_source(source: Path, flags: list[str]) -> Path:
        """将工程内源文件编译到对应相对目录的对象文件，避免同名源文件互相覆盖。"""
        target=obj/source.relative_to(PROJECT).with_suffix(source.suffix+'.o')
        target.parent.mkdir(parents=True,exist_ok=True)
        run([cc,*flags,'-c',str(source),'-o',str(target)])
        return target

    resource_flags=list(asflags)
    for name in ('ramdisk','testcase_elf'):
        value=getattr(args,name)
        if value is not None:
            resource=value.resolve(strict=True)
            resource_flags.append('-DOSLAB_'+name.upper()+'_PATH='+json.dumps(str(resource)))
    objects.append(compile_source(PROJECT/'boot/start.S',resource_flags))
    # 阶段版本只替换内核源码；启动、库与整套课程输入仍来自同一工程。
    sources = [args.source_dir.resolve(), *[PROJECT / name for name in ('lib/heap', 'lib/sbi', 'lib/runtime')]]
    for directory in sources:
        for source in sorted(directory.rglob('*')):
            if source.suffix in ('.c','.S'):
                objects.append(compile_source(source,cflags if source.suffix=='.c' else asflags))

    # UART 格式化/行输入库按需从 archive 提取；空入口不调用它们时，
    # 不会因为格式化库而强迫学生先实现 UART。测试固定资源中的弱接口另有未实现诊断。
    uart=[compile_source(p,cflags) for p in sorted((PROJECT/'lib/uart').glob('*.c'))]
    archive=build_dir/'liboslab_uart.a'
    if archive.exists(): archive.unlink()
    run([ar,'rcs',str(archive),*[str(p) for p in uart]])
    # 会话管理强链接，确保公开弱桩不会替代框架已经提供的实现。
    objects.append(compile_source(PROJECT/'lib/virtio/gpu/src/session.c', cflags))
    # 队列、DMA 接入和事件缓冲分开归档，按源码实际调用的函数链接。
    virtio = [compile_source(PROJECT/'lib/virtio'/source, cflags) for source in (
        'gpu/src/virtio_gpu.c', 'input/src/virtio_input.c',
        'input/src/input_dma.c', 'input/src/events.c')]
    virtio_archive = build_dir/'liboslab_virtio.a'
    if virtio_archive.exists(): virtio_archive.unlink()
    run([ar, 'rcs', str(virtio_archive), *[str(p) for p in virtio]])
    # 第一次链接只放等长占位；再从 probe 的实际 PT_LOAD 生成正式描述符。
    print('链接 RV64 内核，生成并核对启动页表。', flush=True)
    placeholder_source=build_dir/'page_table_placeholder.S'
    generate_placeholder(placeholder_source)
    placeholder=obj/'page_table_placeholder.o'
    run([cc,*asflags,'-c',str(placeholder_source),'-o',str(placeholder)])
    lflags=['-m','elf64lriscv','--no-relax','--build-id=none','-z','max-page-size=0x1000','-T',str(PROJECT/'kernel.ld')]
    probe=build_dir/'kernel-probe.elf'
    # 所有公开 API 对象固定链接；学生仍需实现接口或提供自己的功能回调。
    common=[str(p) for p in objects]+[str(path.resolve(strict=True)) for path in args.public_test_objects]+[str(archive), str(virtio_archive)]
    run([ld,*lflags,'-Map='+str(build_dir/'kernel-probe.map'),'-o',str(probe),str(placeholder),*common])
    descriptors=build_dir/'page_table_map.S'
    planned = generate(probe, PROJECT / "config/boot_layout.toml", descriptors)
    descriptor_obj=obj/'page_table_map.o'
    run([cc,*asflags,'-c',str(descriptors),'-o',str(descriptor_obj)])
    elf=build_dir/'kernel-link.elf'
    run([ld,*lflags,'-Map='+str(build_dir/'kernel.map'),'-o',str(elf),str(descriptor_obj),*common])
    # 第二次链接填入描述符以后，逐项核对各段的地址和权限是否仍与第一次相同。
    layout = tomllib.loads((PROJECT / "config/boot_layout.toml").read_text())
    if planned != mappings(read_elf(elf), layout):
        raise ValueError('probe and final boot mappings disagree')
    with (build_dir/'kernel.dis').open('w') as output:
        run([objdump,'-d','-M','no-aliases,numeric',str(elf)],stdout=output)
    # 先更新运行文件，最后原子发布本地产物。两者同路径时只写一次。
    for destination in dict.fromkeys((kernel, build_dir / 'kernel.elf')):
        destination.parent.mkdir(parents=True,exist_ok=True)
        descriptor, temporary=tempfile.mkstemp(prefix='.kernel-',suffix='.elf',dir=destination.parent)
        os.close(descriptor)
        try:
            shutil.copyfile(elf,temporary)
            os.replace(temporary,destination)
        finally:
            Path(temporary).unlink(missing_ok=True)
    elf.unlink()
    print(f'内核已构建：{build_dir / "kernel.elf"}\n运行产物：{kernel}', flush=True)

def main() -> int:
    """解析构建位置和工具参数，先读取完整资源，再执行构建并如实返回失败。"""
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel',type=Path,default=Path('/tmp/oslab/kernel.elf'))
    parser.add_argument('--build-dir',type=Path,default=Path('build'))
    parser.add_argument('--source-dir',type=Path,default=PROJECT/'src')
    parser.add_argument('--riscv-prefix',default='riscv64-unknown-elf-')
    try:
        args = parser.parse_args()
        # 启动前要核对这份本地产物。先撤下它，构建报错或中断时就不能误用旧内核。
        (args.build_dir / 'kernel.elf').unlink(missing_ok=True)
        load_course_resources(args, 'c')
        build(args)
    except (OSError,ValueError,subprocess.SubprocessError) as error:
        print(f'构建失败：{error}', file=sys.stderr)
        return 2
    return 0

if __name__=='__main__':
    raise SystemExit(main())
