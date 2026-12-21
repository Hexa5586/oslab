#!/usr/bin/env python3
"""运行选定的现有 ELF，不隐式重建内核；实际启动参数与清理由 qemu.py 负责。"""
from qemu import main
if __name__ == '__main__':
    raise SystemExit(main('run'))
