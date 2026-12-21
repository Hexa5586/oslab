RISCV_PREFIX ?= riscv64-unknown-elf-
CC := $(RISCV_PREFIX)gcc
CFLAGS := -std=c11 -O2 -ffreestanding -fno-builtin -fno-common \
	-march=rv64imac_zicsr -mabi=lp64 -Wall -Wextra -Werror -Wconversion \
	-Wshadow -Wstrict-prototypes -Wmissing-prototypes -pedantic
CPPFLAGS := -Iinclude
BUILD_DIR ?= build
OBJECT := $(BUILD_DIR)/virtio_gpu.o

.PHONY: all clean
all: $(OBJECT)

$(OBJECT): src/virtio_gpu.c src/rtthread_gpu_protocol.h include/oslab/virtio_gpu.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR)
