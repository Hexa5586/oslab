# Static RV64 argc/argv application. All source inputs belong to user/c.
USER_C_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
RISCV_PREFIX ?= riscv64-unknown-elf-
CC := $(RISCV_PREFIX)gcc
BUILD_DIR ?= build
ARCH := -march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -mno-relax
CFLAGS := $(ARCH) -std=c11 -O2 -ffreestanding -fno-builtin -fno-pic -fno-pie \
  -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
  -ffunction-sections -fdata-sections -fno-ident -g0 -Wall -Wextra -Werror
INCLUDES := -Iinclude -I$(USER_C_ROOT)/include $(addprefix -I,$(wildcard $(USER_C_ROOT)/lib/*/include))
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -nodefaultlibs -static -no-pie \
  -Wl,-T,$(USER_C_ROOT)/linker.ld -Wl,--build-id=none -Wl,--no-relax \
  -Wl,--fatal-warnings -Wl,--orphan-handling=error -Wl,--gc-sections
SOURCES := $(USER_C_ROOT)/start.S $(LOCAL_SOURCES) $(addprefix $(USER_C_ROOT)/,$(LIB_SOURCES))
OBJECTS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(basename $(notdir $(SOURCES)))))
HEADERS := $(wildcard include/oslab/*.h $(USER_C_ROOT)/include/*.h $(USER_C_ROOT)/include/oslab/*.h $(USER_C_ROOT)/lib/*/include/oslab/*.h)
vpath %.c $(sort $(dir $(filter %.c,$(SOURCES))))
vpath %.S $(USER_C_ROOT)
.PHONY: all build clean
all: build
build: $(BUILD_DIR)/$(APP_NAME).elf
$(BUILD_DIR)/%.o: %.c $(HEADERS)
	mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD_DIR)/%.o: %.S
	mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<
$(BUILD_DIR)/$(APP_NAME).elf: $(OBJECTS) $(USER_C_ROOT)/linker.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJECTS)
clean:
	rm -rf -- $(BUILD_DIR)
