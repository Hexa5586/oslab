HERE := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
CLANG ?= clang
OBJCOPY ?= llvm-objcopy
BUILD_DIR ?= $(HERE)/build
TARGET := $(BUILD_DIR)/course-test.gba
OBJECT := $(BUILD_DIR)/course-test.o

.PHONY: all clean
all: $(TARGET)

$(OBJECT): $(HERE)/course-test.S
	@mkdir -p $(BUILD_DIR)
	$(CLANG) --target=armv4t-none-eabi -c -o $@ $<

$(TARGET): $(OBJECT)
	$(OBJCOPY) -O binary --only-section=.text $< $@

clean:
	$(RM) $(OBJECT) $(TARGET)
