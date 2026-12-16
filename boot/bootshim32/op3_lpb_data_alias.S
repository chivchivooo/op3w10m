.syntax unified
.arch_extension sec
.thumb
.section .dxe_ext.text, "ax"
.balign 4

.global op3_lpb_alias_stub
op3_lpb_alias_stub:
    push.w {r0-r12, lr}
#if defined(OP3_KERNEL_LPB_BASIC_DISPLAY) || defined(OP3_KERNEL_LPB_BSOD_VISIBLE)
    sub sp, #24
#else
    sub sp, #8
#endif
    mrs r11, apsr
    // The other Windows CPUs may enter here after the hive was consumed.
    mrc p15, 0, r1, c0, c0, 5
    ubfx r1, r1, #0, #24
    ldr r2, op3_lpb_alias_mpidr
    cmp r1, r2
    bne .Lresume_entry
    // At KiSystemStartup, r0 is the loader parameter block. The Windows
    // mapping is already active. PAR translations check the pages below.
    mrc p15, 0, r1, c1, c0, 0
    tst r1, #1
    beq .Lbad_lpb
    mrrc p15, 0, r8, r9, c7
    mov r4, r0
    lsrs r1, r4, #31
    beq .Lbad_lpb
    ubfx r1, r4, #0, #12
    tst r1, #3
    bne .Lbad_lpb
    movw r2, #0xf9c
    cmp r1, r2
    bhi .Lbad_lpb
    bl .Lreadable
    bne .Lbad_lpb
    ldr r1, [r4]
    cmp r1, #10
    bne .Lbad_lpb
    ldr r1, [r4, #8]
    subs r1, #0x64
    cmp.w r1, #0x19c
    bhi .Lbad_lpb

    // This ARM Winload writes the hive length at RVA 0x30DC and its
    // pointer at 0x30D8. The fields are at 0x5C and 0x60 in this build.
    ldrd r5, r4, [r4, #0x5c]
    cmp.w r5, #0xc000
    blo .Lbad_registry
    cmp.w r5, #0x4000000
    bhi .Lbad_registry
    adds r0, r4, r5
    bcs .Lbad_registry
    lsrs r0, r4, #31
    beq .Lbad_registry
    lsls r0, r4, #20
    bne .Lbad_registry
    mov r0, r4
    bl .Lreadable
    bne .Lbad_registry
    ldr r0, [r4]
    ldr r1, .Lregf
    cmp r0, r1
    bne .Lbad_header
    ldr r0, [r4, #0x28]        // Length of the bins, without the base block
    cmp.w r0, #0xb000
    blo .Lbad_header
    lsls r1, r0, #20
    bne .Lbad_header
    sub.w r1, r5, #0x1000
    cmp r0, r1
    bhi .Lbad_header

    // Find the two named values in the live hive. Value cells can move
    // during log replay, and the two names may share one data cell.
    add.w r7, r4, #0x1000
    strd r7, r0, [sp]
    add.w r10, r7, r0
    movs r4, #0
    movs r6, #0
#if defined(OP3_KERNEL_LPB_BASIC_DISPLAY) || defined(OP3_KERNEL_LPB_BSOD_VISIBLE)
    str r4, [sp, #8]
    str r4, [sp, #12]
    str r4, [sp, #16]
    str r4, [sp, #20]
#endif
.Lscan_page:
    cmp r7, r10
    bhs .Lcheck_pair
    mov r0, r7
    bl .Lreadable
    bne .Lbin_unavailable
.Lscan_word:
    ldrh r0, [r7, #4]
    movw r1, #0x6b76
    cmp r0, r1
    bne .Lscan_next
    ldr r0, [r7, #4]
    ldr r1, .Ldrive_tag
    cmp r0, r1
    beq .Ldrive_candidate
    ldr r1, .Lvolume_tag
    cmp r0, r1
    beq .Lvolume_candidate
#ifdef OP3_KERNEL_LPB_BASIC_DISPLAY
    ldr r1, .Lbdf_tag
    cmp r0, r1
    bne .Lcheck_bsod_tags
    adr r1, .Lbdf_name
    movs r0, #27
    bl .Ldword_vk_match
    bne .Lscan_next
    ldr r0, [sp, #8]
    cmp r0, #0
    bne .Lbad_aliases
    str r7, [sp, #8]
    b .Lscan_next
.Lcheck_bsod_tags:
#endif
#ifdef OP3_KERNEL_LPB_BSOD_VISIBLE
    ldr r1, .Lddis_tag
    cmp r0, r1
    bne .Lcheck_autoreboot_tag
    adr r1, .Lddis_name
    movs r0, #15
    bl .Ldword_vk_match
    bne .Lscan_next
    ldr r0, [sp, #12]
    cmp r0, #0
    bne .Lbad_aliases
    str r7, [sp, #12]
    b .Lscan_next
.Lcheck_autoreboot_tag:
    ldr r1, .Lar_tag
    cmp r0, r1
    bne .Lcheck_cdump_tag
    adr r1, .Lar_name
    movs r0, #10
    bl .Ldword_vk_match
    bne .Lscan_next
    ldr r0, [sp, #16]
    cmp r0, #0
    bne .Lbad_aliases
    str r7, [sp, #16]
    b .Lscan_next
.Lcheck_cdump_tag:
    ldr r1, .Lcdump_tag
    cmp r0, r1
    bne .Lscan_next
    adr r1, .Lcdump_name
    movs r0, #16
    bl .Ldword_vk_match
    bne .Lscan_next
    ldr r0, [sp, #20]
    cmp r0, #0
    bne .Lbad_aliases
    str r7, [sp, #20]
    b .Lscan_next
#else
    b .Lscan_next
#endif
.Lvolume_candidate:
    adr r1, .Lvolume_name
    movs r0, #48
    bl .Lvalue_name
    bne .Lscan_next
    cmp r6, #0
    bne .Lbad_aliases
    bl .Lvalue_data
    mov r6, r0
    b .Lscan_next
.Ldrive_candidate:
    adr r1, .Ldrive_name
    movs r0, #14
    bl .Lvalue_name
    bne .Lscan_next
    cmp r4, #0
    bne .Lbad_aliases
    bl .Lvalue_data
    mov r4, r0
.Lscan_next:
    adds r7, #4
    ubfx r0, r7, #0, #12
    movw r1, #0xfd8
    cmp r0, r1
    bls .Lscan_word
    add.w r7, r7, #0x1000
    bfc r7, #0, #12
    b .Lscan_page

.Lcheck_pair:
    cmp r4, #0
    beq .Lbad_aliases
    cmp r6, #0
    beq .Lbad_aliases
    adr r5, .Lold_alias
    mov r0, r4
    bl .Lmatch_alias
    bne .Lalready_set
    mov r0, r6
    bl .Lmatch_alias
    bne .Lbad_aliases
    mov r0, r4
    bl .Lwritable
    bne .Lbin_unavailable
    mov r0, r6
    bl .Lwritable
    bne .Lbin_unavailable
    adr r7, .Lnew_alias
    add.w r0, r7, #12
    ldm r0, {r0-r3}
    adds r4, #12
    adds r6, #12
    stm r4, {r0-r3}
    stm r6, {r0-r3}
    mcr p15, 0, r4, c7, c10, 1
    mcr p15, 0, r6, c7, c10, 1
    dsb sy
#ifdef OP3_KERNEL_LPB_VERIFY
    subs r4, #12
    subs r6, #12
    movs r10, #16
    b .Lverify_pair
#else
    b .Lapply_basic_display
#endif

.Lalready_set:
#ifdef OP3_KERNEL_LPB_VERIFY
    movs r10, #19
.Lverify_pair:
#endif
    adr r5, .Lnew_alias
    mov r0, r4
    bl .Lmatch_alias
    bne .Lbad_aliases
    mov r0, r6
    bl .Lmatch_alias
    bne .Lbad_aliases
.Lapply_basic_display:
#ifdef OP3_KERNEL_LPB_BASIC_DISPLAY
    ldr r3, [sp, #8]
    bl .Lzero_dword_vk
#endif
#ifdef OP3_KERNEL_LPB_BSOD_VISIBLE
    ldr r3, [sp, #12]
    bl .Lzero_dword_vk
    ldr r3, [sp, #16]
    bl .Lzero_dword_vk
    ldr r3, [sp, #20]
    bl .Lzero_dword_vk
#endif
#ifdef OP3_KERNEL_LPB_VERIFY
    mov r5, r10
    b .Lreset
#endif
.Lresume:
    mcrr p15, 0, r8, r9, c7
    isb
.Lresume_entry:
    msr APSR_nzcvqg, r11
#if defined(OP3_KERNEL_LPB_BASIC_DISPLAY) || defined(OP3_KERNEL_LPB_BSOD_VISIBLE)
    add sp, #24
#else
    add sp, #8
#endif
    pop.w {r0-r12, lr}
    // Replay the displaced LDR literal and STR, including the native store.
    adr.w r1, op3_lpb_alias_stub
    sub.w r1, r1, #0xf600
    ldr.w r1, [r1, #0xf4]
    str r0, [r1]
    .balign 4
    .global op3_lpb_alias_resume
op3_lpb_alias_resume:
    .inst.w 0xf000b800

.Lreadable:
    mcr p15, 0, r0, c7, c8, 0
    b .Lcheck_par
.Lwritable:
    mcr p15, 0, r0, c7, c8, 1
.Lcheck_par:
    isb
    mrc p15, 0, r1, c7, c4, 0
    tst r1, #1
    bx lr

.Lmatch_alias:
    ldr r3, [r0], #4
    cmn r3, #28
    bgt 2f
    mov r1, r5
    adds r1, #4
    movs r12, #6
1:
    ldr r2, [r0], #4
    ldr r3, [r1], #4
    cmp r2, r3
    bne 2f
    subs.w r12, r12, #1
    bne 1b
2:
    bx lr

.Lvalue_name:
    // r7 points at a candidate cell size, before the vk signature.
    adds r3, r0, #24
    ubfx r2, r7, #0, #12
    add r2, r3
    cmp.w r2, #0x1000
    bhi 2b
    ldr r2, [r7]
    cmn r2, r3
    bgt 2b
    ldr r2, [r7, #8]
    cmp r2, #24
    bne 2b
    ldr r2, [r7, #16]
    cmp r2, #3
    bne 2b
    ldrh r2, [r7, #20]
    cmp r2, #1
    bne 2b
    add.w r12, r7, #24
5:
    ldrb r2, [r12], #1
    ldrb r3, [r1], #1
    cmp r2, r3
    bne 2b
    subs r0, #1
    bne 5b
    bx lr

.Lvalue_data:
    ldr r0, [r7, #12]
    tst r0, #7
    bne .Lbad_aliases
    ldrd r2, r3, [sp]
    subs r3, #28
    cmp r0, r3
    bhi .Lbad_aliases
    adds r0, r2
    ubfx r3, r0, #0, #12
    movw r2, #0xfe4
    cmp r3, r2
    bhi .Lbad_aliases
    push {r0, lr}
    bl .Lreadable
    pop {r0, lr}
    bne .Lbin_unavailable
    bx lr

#if defined(OP3_KERNEL_LPB_BASIC_DISPLAY) || defined(OP3_KERNEL_LPB_BSOD_VISIBLE)
.Ldword_vk_match:
    // r0 = name_len, r1 = name_ptr, r7 = candidate vk cell
    adds r3, r0, #24
    ubfx r2, r7, #0, #12
    add r2, r3
    cmp.w r2, #0x1000
    bhi 7f
    ldr r2, [r7]
    cmn r2, r3
    bgt 7f
    ldr r2, [r7, #8]
    ldr r3, .Ldword_dlen
    cmp r2, r3
    bne 7f
    ldr r2, [r7, #16]
    cmp r2, #4
    bne 7f
    ldrh r2, [r7, #20]
    cmp r2, #1
    bne 7f
    add.w r12, r7, #24
6:
    ldrb r2, [r12], #1
    ldrb r3, [r1], #1
    cmp r2, r3
    bne 7f
    subs r0, #1
    bne 6b
7:
    bx lr

.Lzero_dword_vk:
    cmp r3, #0
    beq .Lbad_aliases
    ldr r2, [r3, #12]
    cbz r2, 8f
    push {r3, lr}
    mov r0, r3
    bl .Lwritable
    pop {r3, lr}
    bne .Lbin_unavailable
    movs r0, #0
    str r0, [r3, #12]
    mcr p15, 0, r3, c7, c10, 1
    dsb sy
8:
    bx lr
#endif

.Lbad_lpb:
    movs r5, #0
    b .Lreset
.Lbad_registry:
    movs r5, #2
    b .Lreset
.Lbad_header:
    movs r5, #4
    b .Lreset
.Lbad_aliases:
    movs r5, #6
    b .Lreset
.Lbin_unavailable:
    movs r5, #8
.Lreset:
    mrc p15, 0, r0, c14, c0, 0
    mul r5, r5, r0
    mrrc p15, 1, r6, r7, c14
3:
    mrrc p15, 1, r0, r1, c14
    subs r0, r0, r6
    cmp r0, r5
    blo 3b
    ldr r0, .Lpsci_reset
    .global op3_lpb_alias_reset
op3_lpb_alias_reset:
    smc #0
4:
    wfi
    b 4b

.balign 4
.Lregf: .word 0x66676572
.Lpsci_reset: .word 0x84000009
.Ldrive_tag: .word 0x000e6b76
.Lvolume_tag: .word 0x00306b76
#if defined(OP3_KERNEL_LPB_BASIC_DISPLAY) || defined(OP3_KERNEL_LPB_BSOD_VISIBLE)
.Ldword_dlen: .word 0x80000004
#endif
#ifdef OP3_KERNEL_LPB_BASIC_DISPLAY
.Lbdf_tag: .word 0x001b6b76
#endif
#ifdef OP3_KERNEL_LPB_BSOD_VISIBLE
.Lddis_tag: .word 0x000f6b76
.Lar_tag: .word 0x000a6b76
.Lcdump_tag: .word 0x00106b76
#endif
.global op3_lpb_alias_mpidr
op3_lpb_alias_mpidr:
    .word 0
.Lold_alias:
    .word 0xffffffe0, 0x4f494d44, 0x3a44493a
    .word 0x0a0f6733, 0x415f1e38, 0x8b436bbb, 0x13f6bb79
.Lnew_alias:
    .word 0xffffffe0, 0x4f494d44, 0x3a44493a
    .word 0x77771010, 0x44441111, 0x00008888, 0x01000000
.Ldrive_name: .ascii "\\DosDevices\\U:"
.Lvolume_name: .ascii "\\??\\Volume{0a0f6733-1e38-415f-bb6b-438b79bbf613}"
#ifdef OP3_KERNEL_LPB_BASIC_DISPLAY
.Lbdf_name: .ascii "DisableBasicDisplayFallback"
#endif
#ifdef OP3_KERNEL_LPB_BSOD_VISIBLE
.Lddis_name: .ascii "DisplayDisabled"
.Lar_name: .ascii "AutoReboot"
.Lcdump_name: .ascii "CrashDumpEnabled"
#endif
.balign 4
.global op3_lpb_alias_stub_end
op3_lpb_alias_stub_end:
