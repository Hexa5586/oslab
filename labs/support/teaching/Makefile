# 维护者构建普通教学ELF；学生直接使用已给成品。
APP_NAME ?= services
LOCAL_SOURCES := $(abspath $(APP_NAME).c)
LIB_SOURCES := lib/syscall/src/syscall.c lib/brk/src/brk.c lib/mq/src/mq.c lib/app/src/string.c
ifeq ($(APP_NAME),graphics)
LOCAL_SOURCES := $(abspath graphics-demo.c)
LIB_SOURCES += lib/graphics/src/graphics.c
endif
include ../../../user/c/app.mk
ifeq ($(APP_NAME),graphics)
CFLAGS += -DOSLAB_ENABLE_GRAPHICS_V1
endif
