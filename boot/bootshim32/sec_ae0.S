.syntax unified
.arm
.section .text
.global sec_test_start
.global sec_copy_done
.global sec_fd_ready
.global sec_fd_clean_line
.global sec_handoff
.global sec_ae0_marker
.global sec_marker_idle
.global sec_snapshot

sec_test_start:
    ldr r4, =fd_payload_start
    ldr r5, =0x80200000
    ldr r6, =0x180000
    bl copy_words
sec_copy_done:
    // Keep our relocated VBAR live instead of the SEC's silent loop table.
    ldr r0, =0xE320F000
    ldr r1, =0x80200AC0
    str r0, [r1]

#ifdef SEC_PROGRESS
    bl sec_progress_patch
#elif defined(SEC_THUMB_SITE)
    // Replace the Thumb BL at the checkpoint with a BLX to the ARM marker.
    // The address is halfword aligned. Write each halfword separately.
    ldr r0, =sec_thumb_patch
    ldr r1, =SEC_THUMB_SITE
    strh r0, [r1]
    lsr r0, r0, #16
    strh r0, [r1, #2]
#else
    // Replace BLX SEC-main at FD+AE0 with ARM B to our console marker.
    // Encode relative to the final FD destination, not its embedded source.
    ldr r0, =sec_ae0_marker
    ldr r1, =0x80200AE8
    sub r0, r0, r1
    asr r0, r0, #2
    ldr r2, =0x00FFFFFF
    and r0, r0, r2
    orr r0, r0, #0xEA000000
    sub r1, r1, #8
    str r0, [r1]
#endif

    ldr r0, =0x80200000
    ldr r1, =0x80380000
sec_fd_clean_line:
    mcr p15, 0, r0, c7, c14, 1
    add r0, r0, #64
    cmp r0, r1
    blo sec_fd_clean_line
    dsb sy
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c7, c5, 6
    dsb sy
    isb sy
sec_fd_ready:
    ldr r0, =str_copy_ok
    bl con_puts
    bl con_newline
    ldr r0, =str_enter
    bl con_puts
    bl con_newline

    // Console calls clobber r0-r3. Restore the measured LK entry registers.
    ldr r12, =boot_snapshot
    ldm r12, {r0-r3}
    mov r0, #0
    ldr r12, =0x80200BCC
sec_handoff:
    bx r12

#ifndef SEC_PROGRESS
// Reached only by the checkpoint branch in the copied FD.
// Capture the real SEC state before any logging calls or flag changes.
sec_ae0_marker:
    ldr r12, =sec_snapshot
    stmia r12, {r0-r3}
    str sp, [r12, #16]
    str lr, [r12, #20]
    mrs r0, cpsr
    str r0, [r12, #24]
    mrc p15, 0, r0, c12, c0, 0
    str r0, [r12, #28]
    mrc p15, 0, r0, c1, c0, 0
    str r0, [r12, #32]
#ifdef SEC_THUMB_SITE
    ldr r0, =SEC_THUMB_SITE
#else
    ldr r0, =0x80200AE0
#endif
    str r0, [r12, #36]
    ldr r0, =boot_snapshot
    ldr r0, [r0, #8]
    str r0, [r12, #40]

#ifdef SEC_THUMB_SITE
    // BLX sets LR[0] for the Thumb caller. SEC main's zero-fill also
    // covers its own stack frame, so run the console on the low shim stack.
    ldr r0, [r12, #20]
    and r0, r0, #1
    str r0, [r12, #44]
    ldr sp, =0x80007000
#endif
    bl con_init
    ldr r0, =str_reached
    bl con_puts
    bl con_newline
    ldr r8, =marker_lines
    ldr r10, =sec_snapshot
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
    ldr r0, =str_halt
    bl con_puts
    bl con_newline
#ifdef SEC_AUTO_FASTBOOT
    b sec_timed_fastboot
#endif
#endif
sec_marker_idle:
    wfi
    b sec_marker_idle

str_copy_ok: .asciz "FD COPY PATCH OK"
str_enter:   .asciz "ENTER SEC 80200BCC"
#ifndef SEC_PROGRESS
#ifdef SEC_THUMB_SITE
str_reached: .ascii "SEC "
    .ascii SEC_CHECKPOINT_NAME
    .asciz " REACHED"
#else
str_reached: .asciz "SEC AE0 REACHED"
#endif
str_site:    .asciz "SITE="
str_r0:      .asciz "R0="
str_r1:      .asciz "R1="
str_r2:      .asciz "R2="
str_r3:      .asciz "R3="
str_sp:      .asciz "SP="
#ifdef SEC_THUMB_SITE
str_lr:      .asciz "BLXLR="
str_thumb:   .asciz "THUMB="
#else
str_lr:      .asciz "LR="
#endif
str_cpsr:    .asciz "CPSR="
str_vbar:    .asciz "VBAR="
str_sctlr:   .asciz "SCTLR="
str_dtb:     .asciz "LKDTB="
#ifdef SEC_AUTO_FASTBOOT
str_halt:    .asciz "FASTBOOT IN 30 S"
#elif defined(SEC_THUMB_SITE)
str_halt:    .ascii "SEC "
    .ascii SEC_CHECKPOINT_NAME
    .asciz " HALT"
#else
str_halt:    .asciz "SEC AE0 HALT"
#endif
.balign 4
marker_lines:
    .word str_site, 36, str_r0, 0, str_r1, 4, str_r2, 8, str_r3, 12
    .word str_sp, 16, str_lr, 20, str_cpsr, 24, str_vbar, 28, str_sctlr, 32
    .word str_dtb, 40
#ifdef SEC_THUMB_SITE
    .word str_thumb, 44
#endif
    .word 0
.ltorg
.balign 4
sec_snapshot:
    .space 44
#ifdef SEC_THUMB_SITE
    .space 4
#endif
#else
.ltorg
#endif

.section .fd_payload, "a"
.global fd_payload_start
.global fd_payload_end
fd_payload_start:
    .incbin "../out/elite-x3-uefi-nopatch.fd"
fd_payload_end:
