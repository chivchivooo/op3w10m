.syntax unified
.arm

#ifndef VEC_SAVE
#define VEC_SAVE 0x80390F00
#endif

@ Exception vectors and text fault screen.
@ This object is linked into the bootshim image in its own .vec section,
@ placed at 0x80009000 by link_bootshim.ld. It calls the con32 console
@ linked in the main image (0x80008000+). VBAR is set to _vec_start by the
@ bootshim after relocation; code and literals are now at their link addresses.
@ VEC_SAVE is configurable; the relocated build uses 0x80001000 below the
@ image and mode stacks. The old 0x80390F00 default is for legacy builds.
@
@ Output (one line each):
@   UND/PABT/DABT/IRQ/FIQ/SVC
@   LR=........
@   IFAR=/DFAR=/FAR=........
@   IFSR=/DFSR=/FSR=........
@   SPSR=........

.section .vec, "ax"
.global _vec_start
.global vec32_init
.global vec_idle
_vec_start:
    b vec_reset
    b vec_und
    b vec_svc
    b vec_pabt
    b vec_dabt
    b vec_reserved
    b vec_irq
    b vec_fiq

.p2align 8
vec_reset:
vec_reserved:
    b vec_reset

@ Called from SVC after relocation. No stack access until all banked stacks
@ are ready. LR_svc survives the temporary mode switches; r10 is preserved.
vec32_init:
    cpsid aif
    cps #0x1B                   @ UND
    ldr sp, =0x80006000
    cps #0x17                   @ ABT
    ldr sp, =0x80005000
    cps #0x12                   @ IRQ
    ldr sp, =0x80004000
    cps #0x11                   @ FIQ
    ldr sp, =0x80003000
    cps #0x13                   @ SVC
    ldr sp, =0x80007000
    ldr r0, =_vec_start
    mcr p15, 0, r0, c12, c0, 0  @ VBAR
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #0x2000         @ SCTLR.V=0: use VBAR, not high vectors
    bic r0, r0, #0x40000000     @ SCTLR.TE=0: exception handlers use ARM
    mcr p15, 0, r0, c1, c0, 0
    dsb sy
    isb sy
    bx lr

vec_und:
    mov r3, #0
    mov r4, #0
    ldr r0, =str_und
    ldr r1, =str_far
    ldr r2, =str_fsr
    b vec_common

vec_svc:
    mov r3, #0
    mov r4, #0
    ldr r0, =str_svc
    ldr r1, =str_far
    ldr r2, =str_fsr
    b vec_common

vec_pabt:
    mrc p15, 0, r3, c6, c0, 2    @ IFAR
    mrc p15, 0, r4, c5, c0, 1    @ IFSR
    ldr r0, =str_pabt
    ldr r1, =str_ifar
    ldr r2, =str_ifsr
    b vec_common

vec_dabt:
    mrc p15, 0, r3, c6, c0, 0    @ DFAR
    mrc p15, 0, r4, c5, c0, 0    @ DFSR
    ldr r0, =str_dabt
    ldr r1, =str_dfar
    ldr r2, =str_dfsr
    b vec_common

vec_irq:
    mov r3, #0
    mov r4, #0
    ldr r0, =str_irq
    ldr r1, =str_far
    ldr r2, =str_fsr
    b vec_common

vec_fiq:
    mov r3, #0
    mov r4, #0
    ldr r0, =str_fiq
    ldr r1, =str_far
    ldr r2, =str_fsr
    b vec_common

@ r0 = title, r1 = FAR label, r2 = FSR label, r3 = FAR, r4 = FSR.
vec_common:
    cpsid aif                    @ diagnostic handlers halt; prevent IRQ nesting
    ldr r11, =VEC_SAVE
    str lr, [r11, #0]
    str r3, [r11, #4]
    str r4, [r11, #8]
    mrs r5, spsr
    str r5, [r11, #12]
    str r0, [r11, #16]
    str r1, [r11, #20]
    str r2, [r11, #24]

#ifdef VEC_SEC_PROGRESS
    ldr r10, =sec_progress_state
    ldr r9, [r10]
    cmp r9, #2
    beq vec_idle                @ prevent a nested fault from retrying a reset
    cmp r9, #1
    moveq r0, #2
    streq r0, [r10]
#endif
    ldr r0, =con_kick_enable
    mov r1, #1
    str r1, [r0]
#ifdef VEC_SEC_PROGRESS
    cmp r9, #0
    bleq con_init
#else
    bl con_init
#endif
    ldr r0, [r11, #16]
    bl con_puts
    bl con_newline

    ldr r0, =str_lr
    bl con_puts
    ldr r0, [r11, #0]
    bl con_puthex32
    bl con_newline

    ldr r0, [r11, #20]
    bl con_puts
    ldr r0, [r11, #4]
    bl con_puthex32
    bl con_newline

    ldr r0, [r11, #24]
    bl con_puts
    ldr r0, [r11, #8]
    bl con_puthex32
    bl con_newline

    ldr r0, =str_spsr
    bl con_puts
    ldr r0, [r11, #12]
    bl con_puthex32
    bl con_newline

#ifdef VEC_SEC_PROGRESS
    cmp r9, #1
    beq sec_progress_reboot
#endif
vec_idle:
    wfi
    b vec_idle

str_lr:
    .asciz "LR="
str_spsr:
    .asciz "SPSR="
str_far:
    .asciz "FAR="
str_fsr:
    .asciz "FSR="
str_ifar:
    .asciz "IFAR="
str_ifsr:
    .asciz "IFSR="
str_dfar:
    .asciz "DFAR="
str_dfsr:
    .asciz "DFSR="
str_und:
    .asciz "UND"
str_svc:
    .asciz "SVC"
str_pabt:
    .asciz "PABT"
str_dabt:
    .asciz "DABT"
str_irq:
    .asciz "IRQ"
str_fiq:
    .asciz "FIQ"

.align 2
.ltorg
