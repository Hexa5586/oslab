/* 未实现桩只报告事实并结束，绝不伪造成功。
 * 学生的同名强符号覆盖弱符号；诊断经独立辅助对象，公开桩不再复制UART实现。 */
.section .text.course_missing_hook,"ax",@progbits
.weak oslab_uart_put, oslab_uart_try_get, oslab_uart_flush
.global oslab_course_missing_uart_put, oslab_course_missing_uart_get, oslab_course_missing_uart_flush
.set oslab_uart_put, oslab_course_missing_uart_put
.set oslab_uart_try_get, oslab_course_missing_uart_get
.set oslab_uart_flush, oslab_course_missing_uart_flush
/* 分别保留课程自身的地址标签；正常强符号不会覆盖这些标签。
 * 课程驱动在打开精确窗口前识别弱桩，学生无需实现任何探测接口。 */
oslab_course_missing_uart_get:
    li a0, -38
    ret
oslab_course_missing_uart_put:
    la a1, .Lput_missing
    j .Luart_missing
oslab_course_missing_uart_flush:
    la a1, .Lflush_missing
.Luart_missing:
    la a0, .Lunimplemented
    call oslab_judge_case_incomplete
    tail oslab_judge_shutdown
.section .rodata.course_missing_hook,"a",@progbits
.Lunimplemented:
    .asciz "UNIMPLEMENTED"
.Lput_missing:
    .asciz "oslab_uart_put 尚未实现"
.Lflush_missing:
    .asciz "oslab_uart_flush 尚未实现"
.section .note.GNU-stack,"",@progbits

/* 正常功能尚未实现时给出-ENOSYS；由公开driver将本测试用例记为UNIMPLEMENTED。
 * 弱桩不分配、不填成功值，也不代替学生初始化。 */
.section .text.course_missing_normal_api,"ax",@progbits
.macro oslab_missing_normal name
    .weak \name
\name:
    li a0, -38
    ret
.endm
oslab_missing_normal oslab_page_alloc
oslab_missing_normal oslab_page_free
oslab_missing_normal oslab_space_create
oslab_missing_normal oslab_space_destroy
oslab_missing_normal oslab_space_map
oslab_missing_normal oslab_space_unmap
oslab_missing_normal oslab_space_lookup
oslab_missing_normal oslab_space_map_zeroed_range
oslab_missing_normal oslab_space_copy_in
oslab_missing_normal oslab_space_copy_out
oslab_missing_normal oslab_space_activate
oslab_missing_normal oslab_space_execute
oslab_missing_normal oslab_space_brk_init
oslab_missing_normal oslab_space_brk
oslab_missing_normal oslab_minifs_mount
oslab_missing_normal oslab_minifs_unmount
oslab_missing_normal oslab_minifs_lookup
oslab_missing_normal oslab_task_create
oslab_missing_normal oslab_task_create_args
oslab_missing_normal oslab_task_address_space
oslab_missing_normal oslab_task_run_once
oslab_missing_normal oslab_task_set_stdin_owner
oslab_missing_normal oslab_task_run
oslab_missing_normal oslab_task_join
oslab_missing_normal oslab_task_bind_completion
oslab_missing_normal oslab_mq_create
oslab_missing_normal oslab_mq_destroy
oslab_missing_normal oslab_mq_send

/* 可选图形功能未实现也可链接基础课程；空HAL不代表分配成功。 */
.weak oslab_dma_ops
oslab_dma_ops:
    li a0, 0
    ret
oslab_missing_normal oslab_gpu_open
oslab_missing_normal oslab_gpu_close
oslab_missing_normal oslab_display_start
oslab_missing_normal oslab_display_stop
