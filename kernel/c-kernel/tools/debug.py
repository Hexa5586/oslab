#!/usr/bin/env python3
"""暂停启动选定的现有 ELF，提供 GDB 脚本；不隐式重建内核。"""
from qemu import main
if __name__ == '__main__':
    raise SystemExit(main('debug'))
