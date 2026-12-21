ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
HERE := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
UPSTREAM := $(HERE)/upstream
UPSTREAM_SRC := $(UPSTREAM)/src
BUILD_DIR ?= $(HERE)/build
TEXT_ORIGIN ?= 0x200000
RISCV_PREFIX ?= riscv64-unknown-elf-
CC := $(RISCV_PREFIX)gcc
OBJCOPY := $(RISCV_PREFIX)objcopy
NM := $(RISCV_PREFIX)nm
AR := $(RISCV_PREFIX)ar
ARCH := -march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -mno-relax
CPPFLAGS := -I$(HERE)/include/freestanding -I$(UPSTREAM)/include \
	-I$(UPSTREAM_SRC) -I$(UPSTREAM_SRC)/gb -I$(ROOT)/user/c/lib/graphics/include \
	-I$(ROOT)/user/c/lib/syscall/include -I$(ROOT)/user/c/lib/app/include \
	-I$(ROOT)/user/c/lib/brk/include -I$(ROOT)/user/c/include -I$(BUILD_DIR)/include -I$(BUILD_DIR)/include/oslab
CFLAGS := $(ARCH) -std=c11 -O3 -DNDEBUG -ffreestanding -fno-builtin \
	-fno-common -fno-pic -fno-pie -fno-stack-protector -fno-ident -g0 \
	-ffunction-sections -fdata-sections -MMD -MP -Wall -Wextra \
	-Wno-missing-field-initializers -Werror=implicit-function-declaration \
	-DMINIMAL_CORE=2 -DDISABLE_THREADING -DBUILD_STATIC -DM_CORE_GBA \
	-include time.h
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -nodefaultlibs -static -no-pie \
	-Wl,-T,$(HERE)/linker.ld -Wl,--defsym,OSLAB_USER_TEXT_ORIGIN=$(TEXT_ORIGIN) -Wl,--build-id=none -Wl,--no-relax \
	-Wl,-z,max-page-size=0x1000 -Wl,--fatal-warnings \
	-Wl,--orphan-handling=error -Wl,--gc-sections \
	-Wl,-Map,$(BUILD_DIR)/mgba.map

UPSTREAM_SOURCES := $(shell sed -e '/^[[:space:]]*$$/d' $(HERE)/sources.txt)
MGBAS_OBJECTS := $(addprefix $(BUILD_DIR)/obj/upstream/,$(addsuffix .o,$(subst /,_,$(basename $(UPSTREAM_SOURCES)))))
APP_OBJECTS := $(BUILD_DIR)/obj/start.o $(BUILD_DIR)/obj/mgba_user.o \
	$(BUILD_DIR)/obj/freestanding_runtime.o $(BUILD_DIR)/obj/graphics.o \
	$(BUILD_DIR)/obj/syscall.o $(BUILD_DIR)/obj/file.o $(BUILD_DIR)/obj/app_syscall.o \
	$(BUILD_DIR)/obj/brk.o \
	$(BUILD_DIR)/obj/blip_buf.o
ELF := $(BUILD_DIR)/mgba.elf
CONTRACT := $(ROOT)/user/c/lib/syscall/include/oslab/syscall_contract.h
LIBGCC := $(BUILD_DIR)/libgcc-nodbg.a
ORIGINAL_LIBGCC := $(shell $(CC) $(ARCH) -print-libgcc-file-name)

.PHONY: all clean
all: $(ELF)

define upstream_rule
$(BUILD_DIR)/obj/upstream/$(subst /,_,$(basename $(1))).o: $(UPSTREAM_SRC)/$(1)
	@mkdir -p $$(dir $$@)
	$$(CC) $$(CPPFLAGS) $$(CFLAGS) -c $$< -o $$@
endef
$(foreach source,$(UPSTREAM_SOURCES),$(eval $(call upstream_rule,$(source))))

$(BUILD_DIR)/obj/start.o: $(ROOT)/user/c/start.S
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) -c $< -o $@

$(BUILD_DIR)/obj/mgba_user.o: $(HERE)/src/mgba_user.c $(CONTRACT)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DOSLAB_ENABLE_GRAPHICS_V1 -c $< -o $@

$(BUILD_DIR)/obj/freestanding_runtime.o: $(HERE)/src/freestanding_runtime.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/obj/graphics.o: $(ROOT)/user/c/lib/graphics/src/graphics.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DOSLAB_ENABLE_GRAPHICS_V1 -c $< -o $@

$(BUILD_DIR)/obj/syscall.o: $(ROOT)/user/c/lib/syscall/src/syscall.c $(CONTRACT)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/obj/file.o: $(ROOT)/user/c/lib/app/src/file.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/obj/app_syscall.o: $(ROOT)/user/c/lib/app/src/app_syscall.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/obj/brk.o: $(ROOT)/user/c/lib/brk/src/brk.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/obj/blip_buf.o: $(UPSTREAM_SRC)/third-party/blip_buf/blip_buf.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(LIBGCC):
	@mkdir -p $(dir $@)
	$(OBJCOPY) --strip-debug $(ORIGINAL_LIBGCC) $@

$(ELF): $(APP_OBJECTS) $(MGBAS_OBJECTS) $(LIBGCC) $(HERE)/linker.ld $(HERE)/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $(APP_OBJECTS) $(MGBAS_OBJECTS) $(LIBGCC)
	@undefined="$$($(NM) -u $@)"; if [ -n "$$undefined" ]; then \
		echo "unresolved symbols in $@:"; echo "$$undefined"; exit 1; fi

# Keep the course headers in the dependency graph for incremental builds.
-include $(APP_OBJECTS:.o=.d) $(MGBAS_OBJECTS:.o=.d)

clean:
	rm -rf $(BUILD_DIR)
