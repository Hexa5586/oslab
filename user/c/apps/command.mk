# 每个命令独立装载。链接器只保留本程序用到的函数和缓冲区。
LOCAL_SOURCES := main.c ../command.c
LIB_SOURCES := lib/app/src/app_syscall.c lib/app/src/file.c lib/app/src/string.c lib/syscall/src/syscall.c
include ../../app.mk
$(BUILD_DIR)/main.o $(BUILD_DIR)/command.o: ../command.h
