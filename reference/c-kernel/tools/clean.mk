# 只删除编译器、链接器和构建脚本生成的文件。运行记录可能需要随作业提交。
.PHONY: clean
clean:
	rm -rf -- build/obj build/cargo-target
	rm -f -- build/kernel.elf build/kernel.map build/kernel.dis \
		build/kernel-probe.elf build/kernel-probe.map build/kernel-link.elf \
		build/page_table_map.S build/page_table_placeholder.S \
		build/liboslab_uart.a build/liboslab_virtio.a
