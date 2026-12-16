.syntax unified
.arch_extension sec
.thumb
.section .dxe_ext.text, "ax"
.balign 4

// The reset probe replaces the entry. The resume probe runs in PAGELK padding
// and uses the loader's stack. Both stay independent of boot services.
.global op3_nt_entry_stub
op3_nt_entry_stub:
#ifdef OP3_KERNEL_SMSS_FILE
    push.w {r0-r3, r12}
    mrs r12, apsr
    mrc p15, 0, r3, c13, c0, 3  // KTHREAD as used by ExGetPreviousMode.
    bic r3, r3, #0x3f
    ldrb.w r0, [r3, #0x15a]
    cmp r0, #1
    bne .Lresume_create_file
    ldr r3, [r3, #0x74]         // Process pointer as used by PsGetCurrentProcess.
    add.w r3, r3, #0x16c       // EPROCESS.ImageFileName.
    adr.w r1, .Lprocess_name
.Lcompare_process_name:
    ldrb r2, [r1], #1
    ldrb r0, [r3], #1
    cbz r2, .Lmatched_process_name
    orr r0, r0, #0x20          // The expected ASCII filenames are lowercase.
    cmp r0, r2
    bne .Lresume_create_file
    b .Lcompare_process_name
.Lmatched_process_name:
#ifdef OP3_NT_WININIT_CREATE
    cbz r0, .Lcheck_image_name
#else
    cbz r0, .Lsmss_observed
#endif
.Lresume_create_file:
    msr APSR_nzcvqg, r12
    pop.w {r0-r3, r12}
#if OP3_NT_PROCESS_SYSCALL_REPLAY == 6
    push {r0-r3}
    push.w {r4-r11, lr}
#elif OP3_NT_PROCESS_SYSCALL_REPLAY == 4
    push.w {r4-r11, lr}
#else
    push.w {r4, r5, fp, lr}
#endif
    .balign 4
    .global op3_nt_resume_create_file
op3_nt_resume_create_file:
    .inst.w 0xf000b800
#ifdef OP3_NT_WININIT_CREATE
.Lcheck_image_name:
    push.w {r4-r9, lr}
    mov r9, r12
    mrrc p15, 0, r7, r8, c7
    // RtlCreateUserProcess supplies a PS_ATTRIBUTE_LIST as argument 11.
    // Only inspect mapped, readable user pages in the selected SMSS call.
    ldr r4, [sp, #72]
    tst r4, #3
    bne .Lother_image
    mov r0, r4
    bl .Lprobe_user_address
    bne .Lother_image
    ldr r5, [r4]
    subs r5, #4
    cmp r5, #0x100
    bhi .Lother_image
    tst r5, #15
    bne .Lother_image
    adds r4, #4
    adds r5, r4
    subs r0, r5, #1
    bl .Lprobe_user_address
    bne .Lother_image
    ldr r6, .Limage_attribute
.Lnext_attribute:
    cmp r4, r5
    bhs .Lother_image
    ldr r0, [r4]
    cmp r0, r6
    beq .Limage_name_attribute
    adds r4, #16
    b .Lnext_attribute
.Limage_name_attribute:
    ldrd r0, r4, [r4, #4]     // byte count and UTF-16 pointer
    cmp.w r0, #0x800
    bhi .Lother_image
    subs r6, r0, #22
    blo .Lother_image
    orr r0, r4, r6
    tst r0, #1
    bne .Lother_image
    adds r4, r6
    bcs .Lother_image
    add.w r0, r4, #21
    bl .Lprobe_user_address
    bne .Lother_image
    mov r0, r4
    cbz r6, .Lprobe_basename
    subs r0, #2
.Lprobe_basename:
    bl .Lprobe_user_address
    bne .Lother_image
    cbz r6, .Lcompare_basename
    ldrh r0, [r0]
    cmp r0, #92               // backslash
    beq .Lcompare_basename
    cmp r0, #'/'
    bne .Lother_image
.Lcompare_basename:
    adr r1, .Lwininit_name
    movs r2, #11
.Lnext_character:
    ldrh r0, [r4], #2
    ldrb r3, [r1], #1
    orr r0, r0, #0x20
    cmp r0, r3
    bne .Lother_image
    subs r2, #1
    bne .Lnext_character

#ifdef OP3_NT_WININIT_ATTEMPT
    b .Lsmss_observed
#else
    mcrr p15, 0, r7, r8, c7
    isb
    mov r12, r9
    pop.w {r4-r9, lr}
    msr APSR_nzcvqg, r12
    pop.w {r0-r3, r12}
    // Only this diagnostic call returns to the probe. Its arguments and
    // stack retain the native layout, including stack argument 11.
    adr.w lr, .Lwininit_status
    orr.w lr, lr, #1
    push {r0-r3}
    push.w {r4-r11, lr}
    .balign 4
    .global op3_nt_wininit_native
op3_nt_wininit_native:
    .inst.w 0xf000b800
.Lwininit_status:
    b .Lsmss_observed
#endif
.Lother_image:
    mcrr p15, 0, r7, r8, c7
    isb
    mov r12, r9
    pop.w {r4-r9, lr}
    b .Lresume_create_file

.Lprobe_user_address:
    cmp.w r0, #0x10000
    blo .Linvalid_user_address
    cmp.w r0, #0x80000000
    bhs .Linvalid_user_address
    mcr p15, 0, r0, c7, c8, 2
    isb
    mrc p15, 0, r1, c7, c4, 0
    tst r1, #1
    bx lr
.Linvalid_user_address:
    movs r1, #1
    cmp r1, #0
    bx lr
#endif
.Lsmss_observed:
#endif
#ifdef OP3_KERNEL_RESUME
.Lresume_start:
    push.w {r0-r9, r12, lr}
    mrs r9, apsr
    mrc p15, 0, r8, c1, c0, 0
    and r8, r8, #1
    cmp r8, #0
    beq .Lpaint
    mrrc p15, 0, r6, r7, c7    // preserve PAR across address translations
.Lpaint:
#else
    cpsid if
#endif
#ifndef OP3_NT_TIMER_ONLY
    ldr r4, .Lfb
    movs r5, #48                 // a green band, visible even with the whole panel dark
1:
    mov r0, r4
    bl .Lidentity_write
    cbz r0, 5f
    mov r1, r4
    add.w r4, r4, #4096
    ldr r2, .Lgreen
2:
    str r2, [r1], #4
    cmp r1, r4
    blo 2b
    sub.w r1, r4, #4096
3:
    mcr p15, 0, r1, c7, c10, 1
    adds r1, #64
    cmp r1, r4
    blo 3b
    subs r5, #1
    bne 1b
    dsb sy
    ldr r4, .Lkick
    mov r0, r4
    bl .Lidentity_write
    cbz r0, 5f
    movs r1, #1
    str r1, [r4]
    dsb sy
5:
#endif
    // The architected timer is available without a framebuffer mapping.
#ifdef OP3_KERNEL_RESUME
    mrc p15, 0, r3, c14, c0, 0
    lsl.w r3, r3, #OP3_NT_ENTRY_WAIT_SHIFT
    mrrc p15, 1, r4, r5, c14
6:
    mrrc p15, 1, r0, r1, c14
    subs r0, r0, r4
    cmp r0, r3
    blo 6b

    adr.w r0, .Lresume_start
    sub.w r0, r0, #OP3_NT_CAVE_DELTA
    cmp r8, #0
    beq .Lrestore_word
    mcr p15, 0, r0, c7, c8, 1
    isb
    mrc p15, 0, r1, c7, c4, 0
    tst r1, #1
    bne .Lreplay_word
.Lrestore_word:
    ldr r1, op3_nt_resume_original_word
    str r1, [r0]
    mcr p15, 0, r0, c7, c10, 1
    dsb sy
    movs r1, #0
    mcr p15, 0, r1, c7, c5, 0
    mcr p15, 0, r1, c7, c5, 6
    dsb sy
    isb
    bl .Lrestore_par
    msr APSR_nzcvqg, r9
    pop.w {r0-r9, r12, lr}
    .balign 4
    .global op3_nt_resume_entry_branch
op3_nt_resume_entry_branch:
    .inst.w 0xf000b800           // set to the restored entry before patching it

.Lreplay_word:
    bl .Lrestore_par
    msr APSR_nzcvqg, r9
    pop.w {r0-r9, r12, lr}
    // Replay the displaced LDR r1,[pc,#0xf0] and STR r0,[r1]. The literal
    // remains in the original code and is read through the current mapping.
    adr.w r1, .Lresume_start
    sub.w r1, r1, #OP3_NT_CAVE_DELTA
    ldr.w r1, [r1, #0xf4]
    str r0, [r1]
    .balign 4
    .global op3_nt_resume_next_branch
op3_nt_resume_next_branch:
    .inst.w 0xf000b800           // set to the original entry + 4

.Lrestore_par:
    cmp r8, #0
    beq 7f
    mcrr p15, 0, r6, r7, c7
    isb
7:
    bx lr
#else
#ifdef OP3_NT_UFS_CONFIG_TIMING
    mov r10, r6                 // Storport configuration before r6 is reused.
#elif defined(OP3_NT_UFS_MODE_TIMING)
    ldr r10, [sp]               // Fifth argument, the configuration block.
#endif
    mrc p15, 0, r6, c14, c0, 0
#ifdef OP3_NT_FPU_TIMING
    ldr.w r2, [r3, #0x50c]
    movs r5, #8
    tst r2, #0x80
    beq 4f
    movs r5, #16
4:
    mul r6, r6, r5
#elif defined(OP3_NT_BUGCHECK_TIMING)
#if defined(OP3_NT_BUGCHECK_TIMER110) || defined(OP3_NT_TIMER_STATUS_SHIFT) || defined(OP3_NT_TIMER_GSIV)
    movs r5, #24
    cmp r0, #0x5c
    bne 4f
    cmp.w r1, #0x110
    bne 4f
    ubfx r3, lr, #0, #12
    movw r0, #0xc13
    cmp r3, r0
    bne 4f
#ifdef OP3_NT_TIMER_GSIV
    // HAL's timer registration copies the GSIV to offset 0x48 of the resource.
    cbz r2, 4f
    ldr r0, [r2, #0x48]
    sub.w r3, r0, #26
    cmp r3, #4
    bhi 3f
    add.w r5, r3, #8
    b 4f
3:
    sub.w r3, r0, #62
    cmp r3, #1
    bhi 2f
    add.w r5, r3, #14
    b 4f
2:
    movs r5, #20
#elif defined(OP3_NT_TIMER_STATUS_SHIFT)
    ldr r0, [sp]
#if OP3_NT_TIMER_STATUS_SHIFT != 0
    lsr.w r0, r0, #OP3_NT_TIMER_STATUS_SHIFT
#endif
    and r5, r0, #15
    adds r5, #8
#else
    ldr r0, [sp]
    ldr r3, .Ltimer_status
    cmp r0, r3
    bne 3f
    movs r5, #8
    b 4f
3:
    ldr r3, .Ltimer_invalid
    cmp r0, r3
    ite eq
    moveq r5, #12
    movne r5, #16
#endif
4:
#elif defined(OP3_NT_BUGCHECK_PARAM2)
    movs r5, #24
    cmp r0, #0x5c
    bne 4f
    cmp.w r1, #0x8000
    bne 4f
    cmp r2, #0xb
    bne 3f
    movs r5, #8
    b 4f
3:
    ldr r3, .Lhal_allocator_error
    cmp r2, r3
    bne 4f
    movs r5, #16
4:
#elif defined(OP3_NT_BUGCHECK_PARAM1) || defined(OP3_NT_BUGCHECK_CALLER110)
    cmp r0, #0x5c
    bne 4f
#ifdef OP3_NT_BUGCHECK_CALLER110
    cmp.w r1, #0x110
    bne 4f
    ubfx r1, lr, #0, #12
#endif
    adr.w r2, .Lhal_status_codes
    adr.w r0, .Lhal_status_end
    movs r5, #6
3:
    ldrh r3, [r2], #2
    cmp r3, r1
    beq 5f
    adds r5, #1
    cmp r2, r0
    blo 3b
4:
    movs r5, #30
5:
#elif defined(OP3_NT_BUGCHECK_SHIFT)
    // Code 0..255: one hexadecimal digit plus 8 s. A larger code uses 24 s.
    lsrs r5, r0, #8
    bne 4f
#if OP3_NT_BUGCHECK_SHIFT != 0
    lsr.w r0, r0, #OP3_NT_BUGCHECK_SHIFT
#endif
    and r5, r0, #0xf
    adds r5, #8
    b 3f
4:
    movs r5, #24
3:
#else
    movs r5, #24
    cmp r0, #0x5D
    bne 4f
    movs r5, #16
    cmp r1, #9
    bne 4f
    movs r5, #8
4:
#endif
    mul r6, r6, r5
#elif defined(OP3_NT_UFS_MODE_TIMING)
    movs r5, #2
    cmp r10, #0
    beq 4f
    ldrb.w r1, [r10, #0xb5]
    cbnz r1, 3f
    ldr.w r1, [r10, #8]
    cmp r1, #5
    ite eq
    moveq r5, #8                // PCI configuration path.
    movne r5, #5                // Ordinary non-PCI initialization.
    b 4f
3:
    ldr.w r1, [r10, #0x3c]
    cmp r1, #0
    ite eq
    moveq r5, #14               // Extended mode with no context.
    movne r5, #11               // Extended mode with a supplied context.
4:
    mul r6, r6, r5
#elif defined(OP3_NT_UFS_CONFIG_TIMING)
    mov r0, r5                  // Miniport device extension.
    movs r5, #14                // Missing memory resource.
    ldr.w r1, [r10, #0x34]
    cbz r1, 4f
    ldr.w r1, [r10, #0x38]
    cbz r1, 4f
    movs r5, #11                // First memory resource has a different base.
    ldrd r2, r3, [r1]
    cbnz r3, 4f
    movw r3, #0x4000
    movt r3, #0x0062
    cmp r2, r3
    bne 4f
    ldr.w r1, [r0, #0x944]
    tst r1, #0x40000000
    ite ne
    movne r5, #5                // Qualcomm path and the expected HCI resource.
    moveq r5, #8                // HCI resource present, Qualcomm path not enabled.
4:
    mul r6, r6, r5
#elif defined(OP3_NT_UFS_MAP_TIMING)
    ldr r0, [r5]                // StorPortGetDeviceBase result in the device extension.
    cmp r0, #0
    ite eq
    moveq r5, #10
    movne r5, #5
    mul r6, r6, r5
#elif defined(OP3_NT_UFS_LINKUP_TIMING) || defined(OP3_NT_UFS_NOP_TIMING)
#ifdef OP3_NT_UFS_LINKUP_TIMING
    cmp r4, #5                  // LINKSTARTUP retry count.
#else
    cmp.w r8, #5                // UTP NOP retry count.
#endif
    ite eq
    moveq r5, #10
    movne r5, #5
    mul r6, r6, r5
#elif defined(OP3_NT_WININIT_CREATE) && !defined(OP3_NT_WININIT_ATTEMPT)
#ifdef OP3_NT_WININIT_STATUS_SHIFT
#if OP3_NT_WININIT_STATUS_SHIFT != 0
    lsr.w r0, r0, #OP3_NT_WININIT_STATUS_SHIFT
#endif
    and r5, r0, #15
    add.w r5, r5, r5
    adds r5, #6
#else
    adr.w r1, .Lwininit_status_codes
    movs r5, #6
1:
    ldr r2, [r1], #4
    cmp r0, r2
    beq 2f
    adds r5, #2
    cmp r5, #32
    blo 1b
2:
#endif
    mul r6, r6, r5
#elif defined(OP3_NT_POST_WAIT)
#ifdef OP3_NT_STATUS_TIMING
    cmp r0, #0
    ite mi
    movmi r5, #12
    movpl r5, #5
#else
    movs r5, #OP3_NT_POST_WAIT
#endif
    mul r6, r6, r5
#else
    lsl.w r6, r6, #OP3_NT_ENTRY_WAIT_SHIFT
#endif
    mrrc p15, 1, r7, r8, c14
6:
    mrrc p15, 1, r0, r1, c14
    subs r0, r0, r7
    cmp r0, r6
    blo 6b
    ldr r0, .Lreset
.global op3_nt_entry_reset_smc
op3_nt_entry_reset_smc:
    smc #0
7:
    wfi
    b 7b
#endif

#ifndef OP3_NT_TIMER_ONLY
.Lidentity_write:
    mrc p15, 0, r1, c1, c0, 0
    tst r1, #1
    beq 8f
    mcr p15, 0, r0, c7, c8, 1
    isb
    mrc p15, 0, r1, c7, c4, 0
    tst r1, #1
    bne 9f
    eors r1, r0
    lsrs r1, #12
    bne 9f
8:
    movs r0, #1
    bx lr
9:
    movs r0, #0
    bx lr

.balign 4
.Lfb: .word 0x83400000
.Lgreen: .word 0x0000A000
.Lkick: .word 0x0090201C
#endif
.balign 4
#ifdef OP3_KERNEL_RESUME
.global op3_nt_resume_original_word
op3_nt_resume_original_word: .word 0
#else
.Lreset: .word 0x84000009
#endif
#if defined(OP3_NT_WININIT_CREATE) && !defined(OP3_NT_WININIT_ATTEMPT) && !defined(OP3_NT_WININIT_STATUS_SHIFT)
.Lwininit_status_codes:
    .word 0, 0xc0000034, 0xc000003a, 0xc0000022, 0xc000007b, 0xc0000135, 0xc0000428
    .word 0xc0000142, 0xc0000017, 0xc000000d, 0xc000000f, 0xc000009a, 0xc0000225
#endif
#ifdef OP3_NT_WININIT_CREATE
.Limage_attribute: .word 0x20005
.Lwininit_name: .ascii "wininit.exe"
.balign 4
#endif
#ifdef OP3_KERNEL_SMSS_FILE
.Lprocess_name: .asciz OP3_NT_PROCESS_NAME
    .balign 4
#endif
#ifdef OP3_NT_BUGCHECK_PARAM2
.Lhal_allocator_error: .word 0x08675309
#endif
#ifdef OP3_NT_BUGCHECK_TIMER110
.Ltimer_status: .word 0xc00000bb
.Ltimer_invalid: .word 0xc000000d
#endif
#if defined(OP3_NT_BUGCHECK_PARAM1) || defined(OP3_NT_BUGCHECK_CALLER110)
.Lhal_status_codes:
#ifdef OP3_NT_BUGCHECK_CALLER110
    // Low twelve bits of return PCs from the HAL's subcode 0x110 call sites.
    .hword 0x933, 0x375, 0xa2d, 0xc13, 0xe9f, 0x739, 0xc99, 0x35d
#else
    // Parameter 1 values at KeBugCheckEx(0x5c, ...) sites in this HAL and kernel.
    .hword 0, 0x104, 0x10c, 0x10e, 0x110, 0x113, 0x114, 0x115
    .hword 0x200, 0x201, 0x202, 0x203, 0x204, 0x300, 0x310, 0x400
    .hword 0x2001, 0x5000, 0x7000, 0x8000, 0x8200, 0x9000, 0xa000
#endif
.Lhal_status_end:
    .balign 4
#endif
.global op3_nt_entry_stub_end
op3_nt_entry_stub_end:
