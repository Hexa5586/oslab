# 学生日常操作在所选语言工程内完成；课程包已经提供全部预编译输入。
.DEFAULT_GOAL := help
.PHONY: help c-kernel rust-kernel reference kernel-docs

help:
	@echo '第一次实验，先选一行进入自己的工程'
	@echo '  cd kernel/c-kernel'
	@echo '  cd kernel/rust-kernel'
	@echo '在工程里执行 make build 和 make run。看到 oslab_main 后按 Ctrl+C 停止。'
	@echo '实验一实现串口并调用测试函数后，再执行 make build 和 make judge。'
	@echo '教材见 docs/，参考内核的说明在 reference/ 下各工程的 docs/index.html。'

c-kernel:
	$(MAKE) -C kernel/c-kernel build

rust-kernel:
	$(MAKE) -C kernel/rust-kernel build

reference:
	$(MAKE) -C reference/rust-kernel build

kernel-docs:
	python3 -B tools/docs/build_kernel_api.py
