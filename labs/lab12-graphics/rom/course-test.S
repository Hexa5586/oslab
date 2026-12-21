/* Original course test ROM. MIT: see the repository root LICENSE. */
.syntax unified
.cpu arm7tdmi
.arm
.section .text, "ax", %progbits

/* mGBA accepts an unfixed header with a branch at byte 0 and zero-filled
 * bytes 4..0x9f. No Nintendo logo, third-party art, BIOS or game data. */
    b _start
    .org 0xc0, 0

_start:
    ldr r0, =0x04000000      /* DISPCNT */
    ldr r1, =0x00000403      /* mode 3, BG2 enabled */
    strh r1, [r0]

frame:
    ldr r0, =0x04000130      /* KEYINPUT, active low */
    ldrh r1, [r0]
    tst r1, #1              /* A: red; released: blue */
    ldreq r2, =0x001f
    ldrne r2, =0x7c00
    ldr r3, =0x06000000      /* mode-3 framebuffer */
    ldr r4, =38400          /* 240 x 160 RGB555 pixels */

pixel:
    strh r2, [r3], #2
    subs r4, r4, #1
    bne pixel
    b frame

    .ltorg
