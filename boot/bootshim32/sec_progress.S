.syntax unified
.arm
.section .text

.global sec_progress_patch
sec_progress_patch:
    push {r4, lr}
    ldr r4, =sec_progress_patches
1:
    ldm r4!, {r0, r1}
    cmp r0, #0
#ifdef SEC_PRECACHE
    beq 2f
#else
    popeq {r4, pc}
#endif
    add r2, r0, #4
    bic r2, r2, #3
    sub r2, r1, r2
    // The builder checks every displacement is in [-4 MiB, 0), so S, J1
    // and J2 are all set. The destination is word-aligned ARM code.
    ubfx r3, r2, #12, #10
    orr r3, r3, #0xf400
    strh r3, [r0]
    ubfx r2, r2, #1, #11
    bic r2, r2, #1
    orr r2, r2, #0xe800
    strh r2, [r0, #2]
    b 1b
#ifdef SEC_PRECACHE
2:
    // Stub low-level UART TX (0x8020ED5C): mov r0, r1; bx lr (0x47704608).
    ldr r0, =0x8020ED5C
    ldr r1, =0x47704608
    str r1, [r0]
#ifdef SEC_POSTCACHE
    // Patch uefiplat.cfg [MemoryMap] in-place so [0x80000000, 0x80200000)
    // (including our shim at 0x80008000 and VBAR at 0x80009000) stays mapped
    // WRITE_BACK after InitCacheWithMemoryMap builds the full page table.
    ldr r0, =0x80211C79
    mov r1, #'#'
    strb r1, [r0]                // comment out "0x80010000, 0x00014000, DBI Dump"
    ldr r0, =0x80211CDC
    mov r1, #'0'
    strb r1, [r0]                // "0x80100000" -> "0x80000000"
    ldr r0, =0x80211CE8
    mov r1, #'2'
    strb r1, [r0]                // "0x00100000" -> "0x00200000"
#ifdef SEC_DXECORE
    bl sec_dxecore_fd_patch
#endif
#endif
    pop {r4, pc}
#endif

// Recreate the original call by tail-branching with its incoming LR and
// original Thumb/ARM target bit. Restore flags and every argument register.
.macro sec_progress_call name, destination, message, first=0, guard
.global \name
\name:
    push {r0-r12, lr}
    mrs r0, apsr
    push {r0, r1}
.if \first
    bl con_init
    ldr r0, =sec_progress_state
    mov r1, #1
    str r1, [r0]
.endif
    ldr r0, =.Ltext_\name
    bl con_puts
    bl con_newline
.ifnb \guard
    bl \guard
.endif
    pop {r0, r1}
    msr APSR_nzcvqg, r0
    pop {r0-r12, lr}
.if \destination
    ldr pc, =\destination
.else
    bx lr
.endif
.pushsection .rodata
.Ltext_\name:
    .asciz "\message"
.popsection
.endm

sec_progress_call sec_ae0_marker,        0x80209051, "39B6 CALL 9050", 1
sec_progress_call sec_progress_906c,     0x80206AE5, "906C 9050 ENTERED"
sec_progress_call sec_progress_9070,     0x8020C7FD, "9070 6AE4 RETURN"
sec_progress_call sec_progress_c824,     0x80203281, "C824 TIMER READ"
sec_progress_call sec_progress_c83c,     0x80200B4C, "C83C TIMER READ OK"
#ifdef SEC_SMEM
// The Elite x3 path changes pinmux for GPIO 23, a camera GPIO on OnePlus 3.
sec_progress_call sec_smem_skip_uart,    0,          "9074 UART SKIPPED"
sec_progress_call sec_smem_9078,         0x802005F0, "9078 UPDATE SCTLR"
sec_progress_call sec_smem_9084,         0x80206685, "9084 SEC MEMORY"
sec_progress_call sec_smem_689c,         0x8020E725, "689C SMEM INIT"
sec_progress_call sec_smem_e750,         0x8020E55D, "E750 READ SMEM FLAG"
#ifdef SEC_SMEM_RAM
sec_progress_call sec_ram_e784,          0x8020EA11, "E784 SMEM FLAG OK", 0, sec_ram_layout_guard
sec_progress_call sec_ram_68b4,          0x80205F39, "68B4 READ RAM 402", 0, sec_ram_item_guard
sec_progress_call sec_ram_missing_item,  0,          "RAM 402 NOT FOUND"
#ifdef SEC_PRECACHE
sec_progress_call sec_precache_908a,     0x80205B7D, "908A MEM INIT OK"
sec_progress_call sec_precache_909c,     0x8020658D, "909C INIT HOBS"
sec_progress_call sec_precache_90ac,     0x802033E9, "90AC BUILD FV HOB"
sec_progress_call sec_precache_90b0,     0x8020B8D1, "90B0 PRINT RAM"
#ifdef SEC_POSTCACHE
sec_progress_call sec_postcache_90b8,    0x802048DD, "90B8 EARLY CACHE", 0, sec_postcache_ttbcr_guard
#endif
#endif
#endif

.global sec_smem_bad_flag
sec_smem_bad_flag:
    ldr r0, =.Lsmem_bad_flag
    b sec_progress_finish
#endif

#ifndef SEC_SMEM_RAM
.global sec_progress_done
sec_progress_done:
#endif
#ifdef SEC_SMEM
#ifdef SEC_SMEM_VERSION
    b sec_smem_versions
#elif !defined(SEC_SMEM_RAM)
    ldr r0, =.Lprogress_done
#endif
sec_progress_finish:
    ldr sp, =0x80007000
#else
    ldr sp, =0x80007000
    ldr r0, =.Lprogress_done
#endif
    bl con_puts
    bl con_newline

.global sec_progress_reboot
sec_progress_reboot:
    cps #0x13
    ldr sp, =0x80007000
    ldr r0, =sec_progress_state
    mov r1, #2
    str r1, [r0]
    ldr r0, =.Lfastboot_in
    bl con_puts
    bl con_newline
    b sec_timed_fastboot

#ifdef SEC_SMEM_VERSION
// E784 is reached with R1 holding the SMEM base. Item 3 is at offset
// 0x40 in the fixed table. Model Elite x3's OR into entry 7 in a register.
sec_smem_versions:
    ldr sp, =0x80007000
    mov r4, r1
    ldr r0, =.Lprogress_done
    bl con_puts
    bl con_newline
    ldr r0, =.Lsmem_base
    bl con_puts
    mov r0, r4
    bl con_puthex32
    bl con_newline
    ldr r0, =0x86000000
    cmp r4, r0
    bne sec_smem_unexpected_base

    add r4, r4, #0x40
    mov r5, #0
    mov r7, #0
.global sec_smem_version_read
sec_smem_version_read:
    ldr r6, [r4, r5, lsl #2]
    mov r1, r6, lsr #16
    cmp r5, #7
    orreq r1, r1, #0xB
    cmp r1, #0
    cmpne r1, #0xB
    addne r7, r7, #1
    cmp r6, #0
    beq 1f
    mov r0, #'V'
    bl con_putc
    mov r0, r5
    bl con_puthex32
    mov r0, #'='
    bl con_putc
    mov r0, r6
    bl con_puthex32
    bl con_newline
1:
    add r5, r5, #1
    cmp r5, #32
    blo sec_smem_version_read
    cmp r7, #0
    ldreq r0, =.Lsmem_version_ok
    ldrne r0, =.Lsmem_version_bad
    b sec_progress_finish
sec_smem_unexpected_base:
    ldr r0, =.Lsmem_unexpected_base
    b sec_progress_finish
#endif

.ltorg
.section .rodata
#ifdef SEC_SMEM
#ifndef SEC_SMEM_RAM
.Lprogress_done: .asciz "E784 SMEM FLAG OK"
#endif
.Lsmem_bad_flag: .asciz "E772 SMEM FLAG BAD"
#else
.Lprogress_done: .asciz "9074 C7FC RETURN"
#endif
.Lfastboot_in: .asciz "FASTBOOT IN 30 S"
#ifdef SEC_SMEM_VERSION
.Lsmem_base: .asciz "SMEM BASE="
.Lsmem_version_ok: .asciz "ELITE X3 MAJOR OK"
.Lsmem_version_bad: .asciz "ELITE X3 MAJOR BAD"
.Lsmem_unexpected_base: .asciz "SMEM BASE UNEXPECTED"
#endif
.balign 4
.global sec_progress_patches
sec_progress_patches:
    .word 0x802039B6, sec_ae0_marker
    .word 0x8020906C, sec_progress_906c
    .word 0x80209070, sec_progress_9070
    .word 0x8020C824, sec_progress_c824
    .word 0x8020C83C, sec_progress_c83c
#ifdef SEC_SMEM
    .word 0x80209074, sec_smem_skip_uart
    .word 0x80209078, sec_smem_9078
    .word 0x80209084, sec_smem_9084
    .word 0x8020689C, sec_smem_689c
    .word 0x8020E750, sec_smem_e750
    .word 0x8020E772, sec_smem_bad_flag
#ifdef SEC_SMEM_RAM
    .word 0x8020E784, sec_ram_e784
    .word 0x8020E7D2, sec_ram_bad_version
    .word 0x802068B4, sec_ram_68b4
#ifdef SEC_PRECACHE
    .word 0x80203F74, sec_precache_assert
    .word 0x8020908A, sec_precache_908a
    .word 0x8020909C, sec_precache_909c
    .word 0x802090AC, sec_precache_90ac
    .word 0x802090B0, sec_precache_90b0
#ifdef SEC_POSTCACHE
    .word 0x80206922, sec_postcache_ram_filter
    .word 0x802090B8, sec_postcache_90b8
#ifdef SEC_DXECORE
    .word 0x8020C38E, sec_uart_to_fb
    .word 0x80206DF8, sec_uart_to_fb
    .word 0x80207864, sec_progress_done
#else
    .word 0x802090EA, sec_postcache_90ea
    .word 0x80209116, sec_postcache_9116
    .word 0x80209142, sec_postcache_9142
    .word 0x80209146, sec_postcache_9146
#ifdef SEC_END
    .word 0x80209150, sec_postcache_9150
    .word 0x8020918E, sec_postcache_918e
    .word 0x802091B4, sec_progress_done
#else
    .word 0x80209150, sec_progress_done
#endif
#endif
#else
    .word 0x802090B8, sec_progress_done
#endif
#else
    .word 0x802068B8, sec_progress_done
#endif
    .word 0x80205F6E, sec_ram_missing_item
    .word 0x80205F98, sec_ram_legacy
#else
    .word 0x8020E784, sec_progress_done
#endif
#else
    .word 0x80209074, sec_progress_done
#endif
    .word 0, 0

.section .data
.balign 4
.global sec_progress_state
sec_progress_state:
    .word 0
