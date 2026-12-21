BUILD_DIR ?= build
USER_C_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
OUTPUT := $(abspath $(BUILD_DIR))
APPS := shell cat echo touch cp wc hexdump grep head calc ls stat mv
.PHONY: all build clean $(APPS)
all: build
build: $(APPS)
$(APPS):
	$(MAKE) -C $(USER_C_ROOT)/apps/$@ all BUILD_DIR=$(OUTPUT)/$@
clean:
	rm -rf -- $(BUILD_DIR)
