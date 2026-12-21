/* 真实U输入只使用普通用户内存与exit(93)。结果页0x60000包含
 * entered / complete / value三字；故障指令后不能到达complete写入。
 * NX目标是有效代码，权限错误地放行时会留下完成标志，不能以非法指令混淆。 */
.section .rodata.oslab_memory_probe,"a"
.balign 4
.option push
.option norvc
.globl oslab_mem_probe_start,oslab_mem_probe_end
.globl oslab_mem_read_page,oslab_mem_read_other,oslab_mem_read_next,oslab_mem_read_kernel
.globl oslab_mem_store_page,oslab_mem_write_page,oslab_mem_execute_page,oslab_mem_nx_payload,oslab_mem_nx_payload_end
.macro ENTER token
 li t1,0x60000
 li t2,\token
 sd t2,0(t1)
.endm
.macro FINISH
 sd a0,16(t1)
 li t2,1
 sd t2,8(t1)
 li a7,93
 ecall
.endm
oslab_mem_probe_start:
oslab_mem_read_page:
 ENTER 1
 li t0,0x20000
 lbu a0,0(t0)
 FINISH
oslab_mem_read_other:
 ENTER 2
 li t0,0x30000
 lbu a0,0(t0)
 FINISH
oslab_mem_read_next:
 ENTER 3
 li t0,0x31000
 lbu a0,0(t0)
 FINISH
oslab_mem_read_kernel:
 ENTER 4
 li t0,0xffffffc000200000
 lbu a0,0(t0)
 FINISH
oslab_mem_store_page:
 ENTER 5
 li t0,0x20000
 sb zero,0(t0)
 li a0,0
 FINISH
oslab_mem_write_page:
 ENTER 7
 li t0,0x20000
 li a0,0x42
 sb a0,0(t0)
 lbu a0,0(t0)
 FINISH
oslab_mem_execute_page:
 ENTER 6
 li t0,0x20000
 jalr zero,t0,0
oslab_mem_nx_payload:
 li t1,0x60000
 li a0,0
 FINISH
oslab_mem_nx_payload_end:
oslab_mem_probe_end:
.option pop
