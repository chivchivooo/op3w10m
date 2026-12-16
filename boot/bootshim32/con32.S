.syntax unified
.arm
.section .text

@ ---------------------------------------------------------------------------
@ con32: tiny text console for the 1080x1920 RGB888 framebuffer at
@ 0x83400000 (stride 3240, B,G,R byte order). 8x8 font, 4x scale, white
@ on the configured background. Cursor is one word: (y << 16) | x, in pixels.
@
@ Public API:
@   con_init        fill background, cursor 0, kick
@   con_putc        r0 = char
@   con_puts        r0 = NUL-terminated string
@   con_puthex32    r0 = value (8 uppercase hex digits)
@   con_newline     x=0, y+=32, kick
@   con_kick        wait PP0_DONE, CTL0 commit
@
@ Font: 8x8 basic, ASCII 0x20-0x5F, public-domain dhepper/font8x8_basic
@ (based on Marcel Sondaar / IBM public-domain VGA fonts). Bit 0 is the
@ leftmost pixel; each glyph is 8 bytes, one byte per row.
@ ---------------------------------------------------------------------------

.global con_init
.global con_putc
.global con_puts
.global con_puthex32
.global con_newline
.global con_kick
.global con_kick_enable

#ifndef CON_BACKGROUND
#define CON_BACKGROUND 0x00FF0000
#endif

@ ---------------------------------------------------------------------------
con_init:
    push {r4-r7, lr}
    ldr r4, =0x83400000
    ldr r5, =CON_BACKGROUND
    movw r6, #0xA400
    movt r6, #0x001F              @ 1080*1920 pixels
1:
    and r0, r5, #0xFF
    strb r0, [r4], #1
    lsr r0, r5, #8
    and r0, r0, #0xFF
    strb r0, [r4], #1
    lsr r0, r5, #16
    and r0, r0, #0xFF
    strb r0, [r4], #1
    subs r6, r6, #1
    bne 1b
    dsb
    ldr r0, =con_cursor
    mov r1, #0
    str r1, [r0]
    bl con_kick
    pop {r4-r7, pc}

@ ---------------------------------------------------------------------------
@ con_kick: wait for PP0_DONE (bounded), then CTL0 commit.
@ con_kick_enable = 0 suppresses kicks (for the one-kick test).
con_kick:
    ldr r3, =con_kick_enable
    ldr r3, [r3]
    cmp r3, #0
    beq 9f
#ifdef CON_CLEAN_FB
    @ SEC enables D-cache before the checkpoint. Publish the entire frame
    @ before each panel commit; only the SEC diagnostic build enables this.
    ldr r0, =0x83400000
    ldr r1, =0x839EEA00
8:
    mcr p15, 0, r0, c7, c10, 1   @ DCCMVAC
    add r0, r0, #64
    cmp r0, r1
    blo 8b
    dsb sy
#endif
    ldr r0, =0x901014
    ldr r1, =0x00000100
    ldr r2, =0x00100000
1:
    ldr r3, [r0]
    tst r3, r1
    bne 2f
    subs r2, r2, #1
    bne 1b
2:
    ldr r0, =0x901018
    mov r1, #0x100
    str r1, [r0]
    dsb
    ldr r0, =0x90201C
    mov r1, #1
    str r1, [r0]
    dsb
9:
    bx lr

@ ---------------------------------------------------------------------------
@ con_putc: r0 = char. Draw 8x8 glyph at 4x. Preserves r4-r11.
con_putc:
    push {r4-r11, lr}
    sub r4, r0, #0x20
    cmp r4, #0x40
    movhs r4, #0x1F               @ out of range -> '?'
    ldr r5, =con_font
    add r5, r5, r4, lsl #3        @ glyph pointer
    ldr r6, =con_cursor
    ldr r7, [r6]
    mov r8, r7, lsl #16
    mov r8, r8, lsr #16           @ x
    mov r9, r7, lsr #16           @ y
    mov r10, #0                   @ row
1:
    ldrb r11, [r5, r10]
    mov r12, #0                   @ bit
2:
    tst r11, #1
    beq 3f
    add r0, r8, r12, lsl #2       @ px = x + bit*4
    add r1, r9, r10, lsl #2       @ py = y + row*4
    bl con_block
3:
    lsr r11, r11, #1
    add r12, r12, #1
    cmp r12, #8
    blt 2b
    add r10, r10, #1
    cmp r10, #8
    blt 1b
    add r8, r8, #32               @ advance cell
    cmp r8, #1024                 @ 33 columns fit at 32 px
    ble 5f
    mov r8, #0
    add r9, r9, #32
    cmp r9, #1920
    blt 4f
    mov r9, #0
4:
    bl con_kick
5:
    mov r7, r9, lsl #16
    orr r7, r7, r8
    str r7, [r6]
    pop {r4-r11, pc}

@ ---------------------------------------------------------------------------
@ con_block: r0=px, r1=py; 4x4 white pixels. Clobbers r0-r3 only.
con_block:
    movw r3, #3240
    mul r2, r1, r3                @ r2 = py*3240; Rd != Rm
    ldr r3, =0x83400000
    add r2, r3, r2
    add r2, r2, r0, lsl #1
    add r2, r2, r0                @ +3*px
    movw r1, #(3240-12)
    mov r3, #4
1:
    mov r0, #0xFF
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    strb r0, [r2], #1
    add r2, r2, r1
    subs r3, r3, #1
    bne 1b
    bx lr

@ ---------------------------------------------------------------------------
con_puts:
    push {r4-r6, lr}
    mov r4, r0
1:
    ldrb r0, [r4], #1
    cmp r0, #0
    beq 2f
    bl con_putc
    b 1b
2:
    pop {r4-r6, pc}

@ ---------------------------------------------------------------------------
con_puthex32:
    push {r4-r6, lr}
    mov r4, r0
    mov r5, #28
1:
    mov r0, r4, lsr r5
    and r0, r0, #0xF
    cmp r0, #10
    addlo r0, r0, #0x30
    addhs r0, r0, #0x37           @ 'A'-'F'
    bl con_putc
    subs r5, r5, #4
    bpl 1b
    pop {r4-r6, pc}

@ ---------------------------------------------------------------------------
con_newline:
    push {r4-r6, lr}
    ldr r4, =con_cursor
    ldr r5, [r4]
    mov r6, r5, lsr #16
    add r6, r6, #32
    cmp r6, #1920
    blt 1f
#ifdef CON_WRAP_CLEAR
    bl con_init
    pop {r4-r6, pc}
#else
    mov r6, #0
#endif
1:
    mov r5, r6, lsl #16
    str r5, [r4]
    bl con_kick
    pop {r4-r6, pc}

.ltorg

.section .rodata
.align 2
#ifdef OP3_BOOT_TRACE
.global con_font
#endif
con_font:
.incbin "con_font.bin"

.section .data
.align 2
con_cursor:
.word 0
con_kick_enable:
.word 1
