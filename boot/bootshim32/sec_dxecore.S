.syntax unified
.arm
.section .sec_ram.text, "ax"

#ifndef DXE_MAX_DRIVERS
#define DXE_MAX_DRIVERS 10
#endif

.macro dxe_hex label, value
    ldr r0, =\label
    bl con_puts
    mov r0, \value
    bl con_puthex32
    bl con_newline
.endm

// Extra FD patches for DXE: shrink HOB pool to 0x2700000, reserve HLOS 1/4, move Display Reserved.
.global sec_dxecore_fd_patch
sec_dxecore_fd_patch:
    push {lr}
    ldr r0, =0x802065A0
    ldr r1, =0x711CF04F          // mov.w r1, #0x2700000
    str r1, [r0]
    ldr r0, =0x802065A6
    ldr r1, =0x701CF104          // add.w r0, r4, #0x2700000
    strh r1, [r0]
    lsr r1, r1, #16
    strh r1, [r0, #2]

    ldr r0, =0x80211D23
    ldr r1, =.Lreserv_str
    bl sec_copy_8bytes
    ldr r0, =0x802126C8
    ldr r1, =.Lreserv_str
    bl sec_copy_8bytes

    ldr r0, =0x8021207A
    mov r1, #'3'
    strb r1, [r0]
#ifdef OP3_GOP_OOBE_ZOOM
    // Display Reserved: 0x83400000..0x84800000. HLOS 3: 0x84800000..0x85800000.
    ldr r0, =0x80212086
    mov r1, #'1'
    strb r1, [r0]
    mov r1, #'4'
    strb r1, [r0, #1]
    ldr r0, =0x8021225F
    mov r1, #'8'
    strb r1, [r0]
    ldr r0, =0x8021226B
    mov r1, #'0'
    strb r1, [r0]
#elif defined(OP3_GOP_1440P) || defined(OP3_GOP_TEST_WIDTH)
    // Display Reserved: 0x83400000, 0x01000000 (16 MiB for larger GOP modes).
    // HLOS 3:           0x84400000, 0x01400000 (20 MiB, up to HYP at 0x85800000)
    ldr r0, =0x80212086
    mov r1, #'1'
    strb r1, [r0]
    mov r1, #'0'
    strb r1, [r0, #1]
    ldr r0, =0x8021225F
    mov r1, #'4'
    strb r1, [r0]
    ldr r0, =0x8021226B
    strb r1, [r0]
#else
    ldr r0, =0x80212087
    mov r1, #'C'
    strb r1, [r0]
#endif
    ldr r0, =0x8021220A
    mov r1, #'2'
    strb r1, [r0]
    mov r1, #'7'
    strb r1, [r0, #1]

    // Disable HP Elite x3 SecureBoot/TPM/TA-loading flags ("SecurityFlag = 0x7F" -> "0x00")
    ldr r0, =0x80213686
    mov r1, #'0'
    strb r1, [r0]
    strb r1, [r0, #1]
    pop {pc}

sec_copy_8bytes:
    mov r2, #8
1:
    ldrb r3, [r1], #1
    strb r3, [r0], #1
    subs r2, r2, #1
    bne 1b
    bx lr

// Mask IRQs/FIQs, clean+invalidate D-cache, and disable MMU before calling LK.
.global sec_disable_mmu_safe
sec_disable_mmu_safe:
    push {r4, lr}
    cpsid if
    mrc p15, 0, r4, c1, c0, 0
    tst r4, #1
    beq 1f
    ldr r0, =0x802018F1          // ArmCleanInvalidateDataCache (Thumb)
    blx r0
    ldr r0, =0x8020057C          // ArmDisableDataCache (ARM)
    blx r0
    ldr r0, =0x80200514          // ArmDisableMmu (ARM)
    blx r0
1:
    pop {r4, pc}

#ifdef OP3_BOOT_TRACE
.global op3_boot_trace_reboot
op3_boot_trace_reboot:
    cpsid aif
    ldr sp, =0x80007000
    mov r4, r0
    bl sec_disable_mmu_safe
    mov r0, r4
    // Keep distinct delays so USB identifies the outcome even if display refresh stalls.
    b sec_timed_fastboot_for
#endif

// Skip >= 4 GiB RAM partitions (base_hi != 0) in sub_80206888 at 0x80206922.
.global sec_postcache_ram_filter
sec_postcache_ram_filter:
    ldr r7, [r0, #0x28]
    ldr r8, [r0, #0x2C]
    cmp r8, #0
    bxeq lr
    ldr lr, =0x80206993
    bx lr

// Clear LK's LPAE TTBCR.EAE=1 and SCTLR.TRE=1/AFE=1/A=1 before EarlyCacheInit.
.global sec_postcache_ttbcr_guard
sec_postcache_ttbcr_guard:
    mov r0, #0
    mcr p15, 0, r0, c2, c0, 2
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #0x30000000
    bic r0, r0, #0x00000002
    mcr p15, 0, r0, c1, c0, 0
    dsb sy
    isb sy
    bx lr

// Live SerialPortWrite tee at 0x8020C38E and 0x80206DF8 (replaces BL 0x8020ED5C).
// Buffers each line, filters verbose DxeCore boilerplate, prints high-signal lines
// ("  - 0xADDR Name.efi", errors, asserts, driver logs) to FB, and stops cleanly
// after DXE_MAX_DRIVERS ".efi" loads.
.global sec_uart_to_fb
sec_uart_to_fb:
    push {r4-r9, lr}
    mov r4, r0
    mov r5, r1
    ldr r0, =sec_fb_live
    ldr r0, [r0]
    cmp r0, #0
    beq 9f

    mov r6, #0
1:
    cmp r6, r5
    bhs 9f
    ldrb r0, [r4, r6]
    add r6, r6, #1
    cmp r0, #'\r'
    beq 1b
    cmp r0, #'\n'
    beq 2f
    // Uppercase and append to sec_line_buf (max 95 chars)
    cmp r0, #'a'
    blt 10f
    cmp r0, #'z'
    suble r0, r0, #0x20
10:
    ldr r7, =sec_line_len
    ldr r8, [r7]
    cmp r8, #95
    bhs 1b
    ldr r9, =sec_line_buf
    strb r0, [r9, r8]
    add r8, r8, #1
    str r8, [r7]
    b 1b

2:
    // NUL-terminate current line
    ldr r7, =sec_line_len
    ldr r8, [r7]
    ldr r9, =sec_line_buf
    mov r0, #0
    strb r0, [r9, r8]
    str r0, [r7]
    cmp r8, #0
    beq 1b

    // Check if line starts with "  INFO:" (DxeCore reset NX bit) -> flush L1 TTBR0
    // + TLB to work around missing DCCMVAC/TLBIALL in ArmCpuDxe ConvertSectionToPages.
    ldr r0, =.Lsk8
    mov r1, r9
19:
    ldrb r2, [r0], #1
    cmp r2, #0
    beq 191f
    ldrb r3, [r1], #1
    cmp r2, r3
    beq 19b
    b 192f
191:
    bl sec_flush_ttbr0_tlb
    b 1b
192:

    // Check if line starts with any noisy DxeCore boilerplate prefix.
    ldr r7, =.Lskip_prefixes
20:
    ldr r0, [r7], #4
    cmp r0, #0
    beq 25f                      // no skip match -> print this line!
    mov r1, r9
21:
    ldrb r2, [r0], #1
    cmp r2, #0
    beq 1b                       // full prefix matched -> skip line!
    ldrb r3, [r1], #1
    cmp r2, r3
    beq 21b
    b 20b

25:
    // Trim leading spaces ("  - 0X..." -> "- 0X...") so 33-col line fits cleanly.
    mov r0, r9
26:
    ldrb r1, [r0]
    cmp r1, #' '
    addeq r0, r0, #1
    beq 26b
    mov r7, r0                   // save trimmed line ptr
    bl dxe_log_record
    ldr r0, =sec_fb_draw
    ldr r0, [r0]
    cmp r0, #0
    beq 262f
    mov r0, r7
    bl con_puts
    bl con_newline
262:

    // Auto-reboot to fastboot after 30s if DXE prints "ASSERT " (e.g. exception/assert)!
    ldr r0, =.Lassert_pfx
    mov r1, r7
265:
    ldrb r2, [r0], #1
    cmp r2, #0
    beq 266f
    ldrb r3, [r1], #1
    cmp r2, r3
    beq 265b
    b 268f
266:
    ldr r0, =sec_fb_live
    mov r1, #0
    str r1, [r0]
    ldr sp, =0x80007000
    bl sec_disable_mmu_safe
    bl dxe_log_replay
    b sec_progress_reboot
268:

    // Stop cleanly on BDS/Ebl milestone lines (before interactive shell prompt).
    mov r0, r7
    bl dxe_should_stop
    cmp r0, #0
    bne 290f

    // Check if line contains ".EFI" (driver loaded!)
    mov r0, r9
27:
    ldrb r1, [r0], #1
    cmp r1, #0
    beq 1b
    cmp r1, #'.'
    bne 27b
    ldrb r1, [r0]
    cmp r1, #'E'
    bne 27b
    ldrb r1, [r0, #1]
    cmp r1, #'F'
    bne 27b
    ldrb r1, [r0, #2]
    cmp r1, #'I'
    bne 27b

    // Dispatch driver-load hooks (ArmCpuDxe XP=0, VariableDxe RAM-var, etc.)
    // right after CoreLoadImage logs "- 0X<BASE>   <NAME>.EFI" and before StartImage.
    mov r0, r7
    bl sec_dispatch_driver_hook

    // Flush L1 TTBR0 + TLB before DxeCore calls StartImage on this driver.
    bl sec_flush_ttbr0_tlb

    // Increment driver count and check DXE_MAX_DRIVERS gate!
    ldr r7, =sec_dxe_driver_count
    ldr r8, [r7]
    add r8, r8, #1
    str r8, [r7]
    cmp r8, #DXE_MAX_DRIVERS
    blo 1b

290:
    // Reached target driver count or BDS/Ebl milestone! Stop cleanly and return to fastboot.
    ldr r7, =sec_dxe_driver_count
    ldr r8, [r7]
    ldr r0, =sec_fb_live
    mov r1, #0
    str r1, [r0]
    ldr sp, =0x80007000
    bl sec_disable_mmu_safe
    bl dxe_log_replay
    ldr r0, =.Ldxe_gate_ok
    bl con_puts
    bl con_newline
    dxe_hex .Ldxe_count, r8
    b sec_progress_reboot

9:
    mov r0, r5
    pop {r4-r9, pc}

// Clear XN on RAM L1 sections [0xA00..0xFFE), clean 16 KiB L1 table to PoC, and flush TLB+BP.
// Prevents Section Permission Fault (IFSR=0x0D) when DXE drivers cross a 1 MiB section boundary.
sec_flush_ttbr0_tlb:
    mrc p15, 0, r0, c2, c0, 0    // TTBR0
    bic r0, r0, #0x3F00
    bic r0, r0, #0x00FF          // 16 KiB aligned L1 base
    add r2, r0, #0x2800          // 0xA00 * 4
    add r3, r0, #0x4000
    sub r3, r3, #8               // 0xFFE * 4
0:
    ldr r1, [r2]
    and r12, r1, #0x13
    cmp r12, #0x12               // 1 MiB Section (bits[1:0]=2) with XN=1 (bit 4)?
    biceq r1, r1, #0x10
    streq r1, [r2]
    add r2, r2, #4
    cmp r2, r3
    blo 0b
    add r1, r0, #0x4000
1:
    mcr p15, 0, r0, c7, c10, 1   // DCCMVAC
    add r0, r0, #64
    cmp r0, r1
    blo 1b
    dsb sy
    mov r0, #0
    mcr p15, 0, r0, c8, c3, 0    // TLBIALLIS
    mcr p15, 0, r0, c8, c7, 0    // TLBIALL
    mcr p15, 0, r0, c7, c5, 0    // ICIALLU
    mcr p15, 0, r0, c7, c5, 6    // BPIALL
    dsb sy
    isb sy
    bx lr

// Parse load base from "- 0X<8HEX>..." and call C hook dxe_on_driver_loaded(base, line).
sec_dispatch_driver_hook:
    push {r4-r5, lr}
    mov r5, r0
    ldrb r1, [r0, #0]
    cmp r1, #'-'
    bne 9f
    ldrb r1, [r0, #2]
    cmp r1, #'0'
    bne 9f
    ldrb r1, [r0, #3]
    cmp r1, #'X'
    bne 9f
    add r1, r0, #4
    mov r4, #0
    mov r2, #8
4:
    ldrb r3, [r1], #1
    cmp r3, #'0'
    blt 9f
    cmp r3, #'9'
    suble r3, r3, #'0'
    ble 5f
    cmp r3, #'A'
    blt 9f
    cmp r3, #'F'
    bgt 9f
    sub r3, r3, #('A' - 10)
5:
    lsl r4, r4, #4
    orr r4, r4, r3
    subs r2, r2, #1
    bne 4b

    mov r0, r4
    mov r1, r5
    bl dxe_on_driver_loaded
    cmp r0, #0
    beq 9f
    mov r4, r0
    bl dxe_log_record
    ldr r0, =sec_fb_draw
    ldr r0, [r0]
    cmp r0, #0
    beq 9f
    mov r0, r4
    bl con_puts
    bl con_newline
9:
    pop {r4-r5, pc}

// Hook at 0x80207864 (replaces MOV R0, R9; BLX R1 right before entering DxeCore).
// On entry: R9 = HobStart, R1 = DxeCore EntryPoint, [0x8020FF60] = DxeCore Base.
.global sec_progress_done
sec_progress_done:
    mov r4, r9                   // HobStart
    mov r5, r1                   // DxeCore EntryPoint
    ldr r0, =0x8020FF60
    ldr r6, [r0]                 // DxeCore Base

    // Enable DEBUG_ERROR | DEBUG_LOAD | DEBUG_WARN (0x80000042) in DxeCore RAM image
    // so DxeCore logs every loaded driver ("  - 0xADDR Name.efi") and any error.
    ldr r0, =0x80000042
    ldr r1, =0x18368
    str r0, [r6, r1]
    ldr r1, =0xEBA0
    str r0, [r6, r1]
    dsb sy

    // Clear framebuffer (now safely RESERVED at 0x83400000, WRITE_THROUGH; MDSS mapped)
    // and print DxeCore handoff header before streaming live DXE output.
    bl dxe_log_reset
    bl con_init
    ldr r0, =.Ldxe_enter
    bl con_puts
    bl con_newline
    dxe_hex .Ldxe_base, r6
    dxe_hex .Ldxe_entry, r5
    dxe_hex .Ldxe_hob, r4

    // Activate live serial->FB console and jump into DxeCore(HobStart)!
    ldr r0, =sec_fb_live
    mov r1, #1
    str r1, [r0]
    ldr r0, =sec_fb_draw
    str r1, [r0]
    mov r0, r4
    blx r5

    // DxeCore should never return; if it does, report and reboot to fastboot.
    ldr sp, =0x80007000
    bl sec_disable_mmu_safe
    ldr r0, =.Ldxe_ret
    bl con_puts
    bl con_newline
    b sec_progress_reboot

// Trap SEC DebugAssert(FileName=r0, LineNumber=r1, Description=r2).
.global sec_precache_assert
sec_precache_assert:
    mov r4, r1
    mov r5, r2
    ldr sp, =0x80007000
    bl sec_disable_mmu_safe
    dxe_hex .Lassert_line, r4
    cmp r5, #0
    beq sec_progress_reboot
    mov r0, r5
    bl con_puts
    bl con_newline
    b sec_progress_reboot

.ltorg
.section .sec_ram.rodata, "a"
.Ldxe_enter:    .asciz "ENTERING DXE CORE"
.Ldxe_base:     .asciz "DXE BASE="
.Ldxe_entry:    .asciz "DXE ENTRY="
.Ldxe_hob:      .asciz "HOB="
.Ldxe_gate_ok:  .asciz "DXE GATE OK"
.Ldxe_count:    .asciz "DRIVERS="
.Ldxe_ret:      .asciz "DXE CORE RETURNED"
.Lassert_line:  .asciz "SEC ASSERT LINE="
.Lassert_pfx:   .asciz "ASSERT "
.Ldbg_ttbr0:    .asciz "TTBR0="
.Ldbg_ttbcr:    .asciz "TTBCR="
.Ldbg_dacr:     .asciz "DACR="
.Ldbg_l1c:      .asciz "L1_FFC="
.Ldbg_l1d:      .asciz "L1_FFD="
.Lreserv_str:   .ascii "BsCode, "
.Lsk0:          .asciz "MEMORY "
.Lsk1:          .asciz "EVALUAT"
.Lsk2:          .asciz "  RESUL"
.Lsk3:          .asciz "INSTALL"
.Lsk4:          .asciz "LOADING"
.Lsk5:          .asciz "FV HOB"
.Lsk6:          .asciz "FV2 HOB"
.Lsk7:          .asciz "  WARNI"
.Lsk8:          .asciz "  INFO:"
.balign 4
.Lskip_prefixes:
    .word .Lsk0, .Lsk1, .Lsk2, .Lsk3, .Lsk4, .Lsk5, .Lsk6, .Lsk7, .Lsk8, 0

.section .sec_ram.data, "aw"
.balign 4
.global sec_fb_live
sec_fb_live:
    .word 0
.global sec_fb_draw
sec_fb_draw:
    .word 0
.global sec_dxe_driver_count
sec_dxe_driver_count:
    .word 0
sec_line_len:
    .word 0
sec_line_buf:
    .space 96
