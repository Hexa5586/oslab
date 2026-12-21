APP_NAME ?= play
LIB_SOURCES := lib/app/src/app_syscall.c lib/app/src/file.c lib/app/src/string.c lib/syscall/src/syscall.c
ifeq ($(APP_NAME),install-play)
LOCAL_SOURCES := install-play.c play-image.S
else
LOCAL_SOURCES := play.c move.c
LIB_SOURCES += lib/graphics/src/graphics.c
endif
include ../../../../user/c/app.mk
CFLAGS += -DOSLAB_ENABLE_GRAPHICS_V1
$(BUILD_DIR)/play.o $(BUILD_DIR)/move.o $(BUILD_DIR)/install-play.o: console.h
$(BUILD_DIR)/play-image.o: CFLAGS += -DPLAY_ELF='"$(abspath $(PLAY_ELF))"'
$(BUILD_DIR)/play-image.o: $(PLAY_ELF)
