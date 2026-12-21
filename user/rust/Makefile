PYTHON ?= python3
BUILD_DIR ?= build
TOOLCHAIN ?= nightly-2026-09-01
TARGET ?= riscv64imac-unknown-none-elf
.PHONY: all build clean rm editor
all: build
build:
	$(PYTHON) tools/build.py --build-dir $(BUILD_DIR) --toolchain $(TOOLCHAIN) --target $(TARGET)
rm editor:
	$(PYTHON) tools/build.py --app $@ --build-dir $(BUILD_DIR) --toolchain $(TOOLCHAIN) --target $(TARGET)
clean:
	rm -rf -- $(BUILD_DIR)
