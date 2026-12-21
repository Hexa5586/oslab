#!/usr/bin/env python3
"""正常启动相同ELF，额外只读tee判题，不替学生选择或补跑。"""
from qemu import main
if __name__ == '__main__':
    raise SystemExit(main('judge'))
