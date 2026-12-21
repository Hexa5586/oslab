/* SPDX-License-Identifier: MIT */
/* 保留 play ELF 的原始字节，安装后 shell 照常通过 spawn 装载它。 */
.section .data.play_image,"aw",@progbits
.globl play_image, play_image_end
play_image:
.incbin PLAY_ELF
play_image_end:
