#!/usr/bin/env python3
"""连接本工程最近一次make debug创建的QEMU；沿用其ELF和端口。"""
import argparse
import os
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=Path('build'))
    parser.add_argument('--gdb', default='gdb-multiarch')
    args = parser.parse_args()
    scripts = sorted(args.build_dir.resolve().glob('launch-*/debug.gdb'))
    if not scripts:
        parser.exit(2, '请先在第一个终端执行make debug并保持运行，再执行make gdb。\n')
    # 启动脚本已经保存本次实际ELF、端口和入口断点，无需另一份调试配置。
    script = scripts[-1]
    print('连接调试会话：' + str(script.parent), flush=True)
    try:
        os.execvp(args.gdb, [args.gdb, '-x', str(script)])
    except OSError as error:
        parser.exit(2, f'无法启动GDB：{error}\n')


if __name__ == '__main__':
    main()
