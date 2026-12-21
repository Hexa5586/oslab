RISCV_PREFIX ?= riscv64-unknown-elf-
CC := $(RISCV_PREFIX)gcc
HOST_CC ?= cc
CFLAGS := -std=c11 -O2 -ffreestanding -fno-builtin -fno-common \
	-march=rv64imac_zicsr -mabi=lp64 -Wall -Wextra -Werror -Wconversion \
	-Wshadow -Wstrict-prototypes -Wmissing-prototypes -pedantic
CPPFLAGS := -Iinclude -I../gpu/include -I../../../include
BUILD_DIR ?= build
OBJECTS := $(addprefix $(BUILD_DIR)/,virtio_input.o input_dma.o events.o)
HEADERS := include/oslab/virtio_input.h include/oslab/input.h \
	../gpu/include/oslab/virtio_gpu.h ../../../include/oslab/graphics.h
.PHONY: all test clean
all: $(OBJECTS)
$(BUILD_DIR)/%.o: src/%.c $(HEADERS)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
test: $(BUILD_DIR)/test-events
	$<
$(BUILD_DIR)/test-events: tests/events.c src/events.c $(HEADERS)
	@mkdir -p $(BUILD_DIR)
	$(HOST_CC) $(CPPFLAGS) -std=c11 -Wall -Wextra -Werror tests/events.c src/events.c -o $@
clean:
	rm -rf $(BUILD_DIR)
