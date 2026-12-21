"""直接调用模块的公开输入生产器；不启动内核。"""
from pathlib import Path
import argparse
import importlib.util
import sys

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--group', required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    sys.path.insert(0, str(ROOT/'labs/tools'))
    from course_catalog import descriptor
    group = ROOT/'labs'/descriptor(args.group)['module']
    sys.path[:0] = [str(group), str(ROOT/'labs/tools'), str(ROOT/'labs/support/judge/host'), str(ROOT)]
    spec = importlib.util.spec_from_file_location('_case_producer', group/'build.py')
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    args.out.mkdir(parents=True, exist_ok=True)
    callback = module.build_inputs if args.group == 'lab12-graphics/graphics-workloads' else module.build
    callback(args.out, 'riscv64-unknown-elf-')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
