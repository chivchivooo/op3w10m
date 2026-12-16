.syntax unified
.arm
.section .text
.global _start
.global relocated_entry
.global console_idle
.global boot_snapshot

#ifndef STOCK_DTB_BYTES
#error Build with build_con32_reloc.sh to supply STOCK_DTB_BYTES
#endif
#if defined(INTENTIONAL_UDF) && !defined(WITH_VECTORS)
#error INTENTIONAL_UDF requires WITH_VECTORS
#endif

_start:
    b _real
    .space 0x20
    .long 0x016F2818
    .long 0
    .long _payload_end - _start
    .long 0x04030201

_real:
    // No stack or absolute image reads until relocation. Save the LK state
    // into the source image itself, so the copy carries it to the link base.
    adr r12, boot_snapshot
    stmia r12, {r0-r3}
    str sp, [r12, #16]
    str lr, [r12, #20]
    mrs r0, cpsr
    str r0, [r12, #24]
    adr r0, _start
    str r0, [r12, #28]
    mrc p15, 0, r0, c1, c0, 0
    str r0, [r12, #32]
    mrc p15, 0, r0, c2, c0, 0
    str r0, [r12, #36]
    mrc p15, 0, r0, c2, c0, 2
    str r0, [r12, #40]
    mrc p15, 0, r0, c3, c0, 0
    str r0, [r12, #44]
    mrc p15, 0, r0, c12, c0, 0
    str r0, [r12, #48]

    adr r4, _start
    movw r5, #:lower16:_start
    movt r5, #:upper16:_start
    movw r6, #:lower16:(_payload_end - _start)
    movt r6, #:upper16:(_payload_end - _start)
    add r1, r4, r6
    ldr r0, [r1]
    movw r7, #0x0DD0
    movt r7, #0xEDFE
    cmp r0, r7
    bne copy_lk_dtb

    // Proven red-reloc path: kernel plus the complete appended DTB section.
    movw r0, #(STOCK_DTB_BYTES & 0xFFFF)
    movt r0, #(STOCK_DTB_BYTES >> 16)
    add r6, r6, r0
    bl copy_words
    b clean_destination

copy_lk_dtb:
    // LK may retain only the executable prefix. r2 is still its original DTB.
    bl copy_words
    ldr r6, [r2, #4]
    rev r6, r6
    add r6, r6, #3
    bic r6, r6, #3
    mov r4, r2
    bl copy_words

clean_destination:
    // r5 is the actual copy end, including the selected DTB in the fallback.
    movw r0, #:lower16:_start
    movt r0, #:upper16:_start
1:
    mcr p15, 0, r0, c7, c14, 1  // DCCIMVAC, 64-byte cache lines
    add r0, r0, #64
    cmp r0, r5
    blo 1b
    dsb sy
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0   // ICIALLU
    mcr p15, 0, r0, c7, c5, 6   // BPIALL
    dsb sy
    isb sy
    movw r12, #:lower16:relocated_entry
    movt r12, #:upper16:relocated_entry
    bx r12

// Non-overlapping source/destination regions on the measured LK boot path.
// No stack; r2 remains untouched for the fallback DTB copy.
copy_words:
    cmp r6, #0
    bxeq lr
1:
    ldr r0, [r4], #4
    str r0, [r5], #4
    subs r6, r6, #4
    bne 1b
    bx lr

#ifdef WITH_SEC_AE0
.global copy_words
#endif

.balign 4
boot_snapshot:
    .space 64
#ifdef WITH_VECTORS
    .space 4                   // live VBAR after vec32_init
#endif

relocated_entry:
    ldr r10, =boot_snapshot
    ldr r0, =_start
    sub r1, r5, r0
    str r1, [r10, #52]          // actual bytes copied
    str r0, [r10, #60]          // destination base

    // Entry M/C/I are known off on this phone; retain that state explicitly.
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #1
    bic r0, r0, #4
    bic r0, r0, #0x1000
    mcr p15, 0, r0, c1, c0, 0
    dsb sy
    isb sy
#ifdef WITH_VECTORS
    // Install only after copying the vectors and initializing mode stacks.
    // vec32_init returns in SVC with a low stack and ARM, low vectors.
    bl vec32_init
    mrc p15, 0, r0, c12, c0, 0
    str r0, [r10, #64]
#endif
    mrc p15, 0, r0, c1, c0, 0
    str r0, [r10, #56]
    ldr sp, =0x80007000          // below the relocated blob and DTB

#ifdef WITH_FASTBOOT_RETURN
    bl con_init
#ifdef WITH_RESET_GUARD_TEST
    mov r0, #4
    bl op3_reset_guard_start
    mov r5, r0
    ldr r0, =str_reset_guard
    bl con_puts
    mov r0, r5
    bl con_puthex32
    bl con_newline
    mov r0, #20
    b sec_timed_fastboot_for
#else
    b sec_timed_fastboot
#endif
#endif

    // Use normal per-line kicks: test multiline output as well as the font.
    bl con_init
    ldr r0, =str_hello
    bl con_puts
    bl con_newline
    ldr r8, =register_lines
1:
    ldr r0, [r8], #4
    cmp r0, #0
    beq 2f
    ldr r9, [r8], #4
    bl con_puts
    ldr r0, [r10, r9]
    bl con_puthex32
    bl con_newline
    b 1b
2:
    ldr r0, =str_ok
    bl con_puts
    bl con_newline
#ifdef WITH_SEC_AE0
    b sec_test_start
#endif
#ifdef WITH_VECTORS
.global exception_probe
exception_probe:
#ifdef INTENTIONAL_UDF
    .inst 0xE7F000F0            // ARM UDF #0: intentional hardware UND test
#else
    nop                        // emulator substitutes fault instructions here
#endif
#endif
#ifdef WITH_FASTBOOT_RETURN
.global sec_marker_idle
sec_marker_idle:
#endif
console_idle:
    wfi
    b console_idle

str_hello: .asciz "HELLO CON32"
str_from:  .asciz "FROM="
str_to:    .asciz "TO="
str_r0:    .asciz "R0="
str_r1:    .asciz "R1="
str_r2:    .asciz "R2="
str_r3:    .asciz "R3="
str_sp:    .asciz "SP="
str_lr:    .asciz "LR="
str_cpsr:  .asciz "CPSR="
str_sctlr: .asciz "SCTLR="
str_ttbr0: .asciz "TTBR0="
str_ttbcr: .asciz "TTBCR="
str_dacr:  .asciz "DACR="
str_vbar:  .asciz "VBAR="
str_bytes: .asciz "BYTES="
str_after: .asciz "SCTLR2="
#ifdef WITH_RESET_GUARD_TEST
str_reset_guard: .asciz "CPU_ON="
#endif
#ifdef WITH_VECTORS
str_vbar2: .asciz "VBAR2="
str_ok:    .asciz "RELOC VECTORS OK"
#else
str_ok:    .asciz "RELOC CON32 OK"
#endif
.balign 4
register_lines:
    .word str_from, 28, str_to, 60
    .word str_r0, 0, str_r1, 4, str_r2, 8, str_r3, 12
    .word str_sp, 16, str_lr, 20, str_cpsr, 24
    .word str_sctlr, 32, str_ttbr0, 36, str_ttbcr, 40
    .word str_dacr, 44, str_vbar, 48, str_bytes, 52, str_after, 56
#ifdef WITH_VECTORS
    .word str_vbar2, 64
#endif
    .word 0
.ltorg
