# 阶段Cargo清单只选择源码，boot/lib和完整固定资源复用本语言工程。
REFERENCE_PROJECT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
STAGE_DIR := $(CURDIR)
STAGE_BUILD := $(STAGE_DIR)/build
STAGE_KERNEL := $(STAGE_BUILD)/kernel.elf
.DEFAULT_GOAL := build
.PHONY: all build run judge debug gdb
all: build
ifneq ($(filter all build,$(MAKECMDGOALS)),)
run debug judge: build
endif
build:
	python3 -B "$(REFERENCE_PROJECT)/tools/build.py" --manifest-path "$(STAGE_DIR)/Cargo.toml" --build-dir "$(STAGE_BUILD)" --kernel "$(STAGE_KERNEL)"
run judge debug:
	python3 -B "$(REFERENCE_PROJECT)/tools/$@.py" --build-dir "$(STAGE_BUILD)" --kernel "$(STAGE_KERNEL)"
gdb:
	python3 -B "$(REFERENCE_PROJECT)/tools/gdb.py" --build-dir "$(STAGE_BUILD)"

# 小写 display 控制是否开窗。大写 DISPLAY 是 Ubuntu 桌面的地址，要保留原值。
ifeq ($(origin display),command line)
run debug judge: private export OSLAB_DISPLAY := $(display)
endif

ifeq ($(origin app),command line)
build: private export OSLAB_APP := $(app)
endif

include $(dir $(lastword $(MAKEFILE_LIST)))clean.mk
