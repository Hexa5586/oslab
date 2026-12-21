#!/usr/bin/env python3
"""把所有模块已生产的成品装配为固定课程资源，不构建学生内核。

物理文件由所属testcase模块持有；资源索引中的稳定逻辑名称不随目录迁移
改变。所有实验始终完整链接，评判范围不参与装配。
"""
from pathlib import Path
import argparse
import json
import shutil
import struct
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from course_catalog import modules

ROOT = Path(__file__).resolve().parents[2]
MAX_PROGRAM_BYTES = 1024 * 1024
PAGE = 4096


def call(argv):
    print('+ ' + ' '.join(map(str, argv)), flush=True)
    subprocess.run([str(x) for x in argv], check=True)


def rename_api(source, target, prefix):
    """Executable/constant API content uses the fixed RX API segment. Mutable
    globals remain ordinary writable kernel data/BSS, so there is no RWX map.
    """
    output = subprocess.check_output([prefix+'objdump', '-h', str(source)], text=True)
    names = set()
    for row in output.splitlines():
        fields = row.split()
        if len(fields) > 2 and fields[0].isdigit():
            name = fields[1]
            if name.startswith(('.text', '.rodata', '.srodata')):
                names.add(name)
    arguments = [prefix+'objcopy']
    for name in sorted(names):
        arguments += ['--rename-section', name+'=.testcase_api'+name]
    call([*arguments, source, target])


def compose(testcase, normal_ramdisk, output, prefix):
    registered_modules = modules(tests_root=testcase)
    manifests = [m['artifacts']/'link.json' for m in registered_modules]
    if not manifests or not all(p.is_file() for p in manifests):
        raise ValueError('complete course input objects are not produced')
    output.mkdir(parents=True, exist_ok=True)
    # 将所有现行实验的成品装入固定环境，包括坏镜像和截断样本。
    # 只从当前模块取文件，避免目录改名后把退役artifacts再次装入。
    files = sorted({p for module in registered_modules
                    for p in module['artifacts'].rglob('*')
                    if p.is_file() and p.suffix in ('.img', '.elf', '.bin', '.gba')})
    teaching = testcase/'support/teaching/artifacts'
    files += sorted(p for p in teaching.glob('*')
                    if p.is_file() and p.resolve() != normal_ramdisk.resolve() and p.suffix in ('.img', '.elf', '.bin', '.gba'))
    if not files:
        raise ValueError('public input inventory is empty')
    page_ids = {}
    pages = []
    refs = []
    entries = []
    inventory = []
    for path in files:
        if path.parent == teaching:
            # 普通应用旧逻辑名称继续有效；新教学ELF有明确的独立名字。
            name = ('teaching/' + path.name if path.name in ('hello-c.elf', 'hello-rust.elf', 'files.elf', 'pause.elf', 'services.elf', 'graphics.elf', 'play.elf', 'install-play.elf',
                                                                    'ls.elf', 'stat.elf', 'mv.elf')
                    else 'lab11-integration/assets/' + path.name)
        else:
            parts = list(path.relative_to(testcase).parts)
            parts[parts.index('artifacts')] = 'inputs'
            name = '/'.join(parts)
        encoded = name.encode('ascii')
        if len(encoded) >= 192:
            raise ValueError(f'input name too long: {name}')
        data = path.read_bytes()
        if path.suffix in ('.elf', '.bin', '.gba') and len(data) > MAX_PROGRAM_BYTES:
            raise ValueError(f'课程原始程序超出1MiB输入上限： {name}')
        first = len(refs)
        for offset in range(0, len(data), PAGE):
            page = data[offset:offset+PAGE].ljust(PAGE, b'\0')
            if not any(page):
                refs.append(0)
            else:
                if page not in page_ids:
                    pages.append(page)
                    page_ids[page] = len(pages)
                refs.append(page_ids[page])
        count = len(refs)-first
        kind = 1 if path.suffix == '.img' else 2
        entries.append(struct.pack('<192sIIII', encoded, len(data), first, count, kind))
        inventory.append({'name': name, 'bytes': len(data), 'kind': kind})
    entry_offset = 32
    ref_offset = entry_offset + len(entries)*208
    data_offset = (ref_offset + len(refs)*4 + PAGE-1) & -PAGE
    size = data_offset + len(pages)*PAGE
    if size > 8*1024*1024:
        raise ValueError('complete input index exceeds fixed ELF slot')
    blob = bytearray(struct.pack('<8sIIIIII', b'OSLABI1\0', len(entries), len(pages), entry_offset, ref_offset, data_offset, size))
    blob += b''.join(entries)
    blob += struct.pack('<'+'I'*len(refs), *refs)
    blob += b'\0'*(data_offset-len(blob))
    blob += b''.join(pages)
    (output/'inputs.bin').write_bytes(blob)
    if normal_ramdisk.stat().st_size > 36*1024*1024:
        raise ValueError('normal ramdisk exceeds fixed slot')
    shutil.copyfile(normal_ramdisk, output/'ramdisk.img')
    support = ROOT/'labs/support/course-resources'
    flags = ['-march=rv64imac_zicsr_zifencei', '-mabi=lp64', '-mcmodel=medany', '-mno-relax', '-O2', '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-pie', '-ffunction-sections', '-fdata-sections']
    scratch = output.parent/'build'
    scratch.mkdir(parents=True, exist_ok=True)
    runtime = scratch/'course-resources-original.o'
    call([prefix+'gcc', *flags, '-I'+str(support), '-c', support/'course-resources.c', '-o', runtime])
    hooks = scratch/'missing-hooks-original.o'
    call([prefix+'gcc', *flags, '-c', support/'missing-hooks.S', '-o', hooks])
    # 公共实验控制/格式源码公开；低层诊断TX单独obj，三个工程分别复制。
    import importlib.util
    builder_path = ROOT/'labs/support/judge/build.py'
    spec = importlib.util.spec_from_file_location('course_judge_builder', builder_path)
    builder = importlib.util.module_from_spec(spec); spec.loader.exec_module(builder)
    judge_objects = builder.build(scratch/'judge-stage', prefix)
    closure = {}
    for language in ('c', 'rust', 'reference'):
        selected = []
        canonical = {}
        for manifest in manifests:
            data = json.loads(manifest.read_text())
            for relative in data['objects'].get(language, data['objects']['rust']):
                source = (manifest.parent/relative).resolve(strict=True)
                key = str(source)
                if key not in canonical:
                    canonical[key] = source
        canonical[str(runtime)] = runtime
        canonical[str(hooks)] = hooks
        for obj in judge_objects:
            canonical[str(obj)] = obj
        directory = output/language
        if directory.exists():
            shutil.rmtree(directory)
        directory.mkdir()
        for index, source in enumerate(canonical.values()):
            target = directory/f'{index:02d}-{source.name}'
            rename_api(source, target, prefix)
            selected.append(target.relative_to(output).as_posix())
        closure[language] = selected
    include = output/'include'
    # Declarations belong to this producer invocation. Comparing new headers
    # against a previous output would reject ordinary public API updates.
    if include.exists():
        shutil.rmtree(include)
    include.mkdir(exist_ok=True)
    for group_manifest in manifests:
        for relative in json.loads(group_manifest.read_text()).get('include_dirs', []):
            directory = (group_manifest.parent/relative).resolve(strict=True)
            for source in sorted(directory.rglob('*')):
                if not source.is_file():
                    continue
                target = include/source.relative_to(directory)
                if target.exists() and target.read_bytes() != source.read_bytes():
                    raise ValueError(f'conflicting public declaration: {target.relative_to(include)}')
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source, target)
    (include/'oslab').mkdir(parents=True, exist_ok=True)
    shutil.copyfile(support/'course-resources.h', include/'oslab/course_resources.h')
    shutil.copyfile(support/'course-resources.h', output/'course-resources.h')
    shutil.copyfile(ROOT/'labs/support/judge/judge.h', include/'oslab/judge.h')
    manifest = {'schema_version': 1, 'kind': 'complete-course-resources', 'groups': [json.loads(p.read_text())['group'] for p in manifests], 'objects': closure,
        'ramdisk': 'ramdisk.img', 'input_index': 'inputs.bin',
        'input_count': len(entries), 'unique_pages': len(pages), 'input_index_bytes': size,
        'inventory': inventory}
    (output/'link.json').write_text(json.dumps(manifest, ensure_ascii=False, indent=2)+'\n')
    runtime.unlink(); hooks.unlink()
    print(f'COMPLETE RESOURCES inputs={len(entries)} index_bytes={size} ramdisk_bytes={normal_ramdisk.stat().st_size}', flush=True)
    return manifest


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--testcase', type=Path, default=ROOT/'labs')
    p.add_argument('--normal-ramdisk', type=Path, default=ROOT/'labs/support/teaching/artifacts/ramdisk.img')
    p.add_argument('--output', type=Path, default=ROOT/'labs/support/course-resources/artifacts')
    p.add_argument('--riscv-prefix', default='riscv64-unknown-elf-')
    args = p.parse_args()
    try:
        compose(args.testcase.resolve(), args.normal_ramdisk.resolve(), args.output.resolve(), args.riscv_prefix)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        p.exit(2, f'COURSE RESOURCE ERROR: {error}\n')

if __name__ == '__main__':
    main()
