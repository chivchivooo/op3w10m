.syntax unified
.arm
.section .sec_ram.text, "ax"

.macro pcache_hex label, value
    ldr r0, =\label
    bl con_puts
    mov r0, \value
    bl con_puthex32
    bl con_newline
.endm

// Clean+invalidate D-cache and disable MMU before touching MDSS/QTimer/LK.
.global sec_disable_mmu_safe
sec_disable_mmu_safe:
    push {r4, lr}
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

// Skip >= 4 GiB RAM partitions (base_hi != 0) in sub_80206888 at 0x80206922
// so 32-bit BuildMemoryMapHobs does not assert pMemRegion->MemBase < 0xFFFFFFFF.
.global sec_postcache_ram_filter
sec_postcache_ram_filter:
    ldr r7, [r0, #0x28]
    ldr r8, [r0, #0x2C]
    cmp r8, #0
    bxeq lr
    ldr lr, =0x80206993
    bx lr

// Guard at 0x802090B8 before EarlyCacheInit: clear LK's LPAE TTBCR.EAE=1
// so ArmConfigureMmu's short-descriptor 16 KiB L1 table works on hardware.
.global sec_postcache_ttbcr_guard
sec_postcache_ttbcr_guard:
    mov r0, #0
    mcr p15, 0, r0, c2, c0, 2    // TTBCR = 0 (short-descriptor format)
    dsb sy
    isb sy
    bx lr

// Lightweight MMU-safe stage markers (RAM only, no MDSS MMIO while MMU is on).
.macro postcache_stage name, bit, dest
.global \name
\name:
    push {r0-r2, lr}
    mrs r2, apsr
    ldr r0, =sec_postcache_stages
    ldr r1, [r0]
    orr r1, r1, #\bit
    str r1, [r0]
    msr APSR_nzcvqg, r2
    pop {r0-r2, lr}
    ldr pc, =\dest
.endm

postcache_stage sec_postcache_90ea, 1, 0x80207569   // LoadAndParsePlatformCfg
postcache_stage sec_postcache_9116, 2, 0x80206A01   // InitSharedLibs
postcache_stage sec_postcache_9142, 4, 0x80204309   // PrintUefiVersion
postcache_stage sec_postcache_9146, 8, 0x802010D5   // BuildMemoryMapHobs
#ifdef SEC_END
postcache_stage sec_postcache_9150, 0x10, 0x8020C615 // BuildGuidDataHob
postcache_stage sec_postcache_918e, 0x20, 0x802042A9 // ProcessFvImageFile (LZMA)
#endif

// Reached at 0x80209150 right before InitMmu (sub_8020C614).
.global sec_progress_done
sec_progress_done:
    ldr sp, =0x80007000
    mrc p15, 0, r4, c1, c0, 0    // live SCTLR (expect M=1)
    mrc p15, 0, r5, c2, c0, 0    // live TTBR0
    mrc p15, 0, r6, c2, c0, 2    // live TTBCR (expect 0)
    mrc p15, 0, r7, c3, c0, 0    // live DACR  (expect 1)
    bl sec_disable_mmu_safe
#ifdef SEC_END
    // LZMA FV decompression from HOB top may have touched 0x83400000 FB;
    // re-init console so the SEC END summary is always crisp and readable.
    bl con_init
#endif
    ldr r0, =.Lpostcache_ok
    bl con_puts
    bl con_newline
    ldr r0, =sec_postcache_stages
    ldr r8, [r0]
    pcache_hex .Lstages, r8
    pcache_hex .Lsctlr, r4
    pcache_hex .Lttbr0, r5
    pcache_hex .Lttbcr, r6
    pcache_hex .Ldacr, r7
    b sec_progress_reboot

// Trap DebugAssert(FileName=r0, LineNumber=r1, Description=r2) even with MMU on.
.global sec_precache_assert
sec_precache_assert:
    mov r4, r1
    mov r5, r2
    ldr sp, =0x80007000
    bl sec_disable_mmu_safe
    ldr r0, =sec_postcache_stages
    ldr r6, [r0]
    pcache_hex .Lstages, r6
    pcache_hex .Lassert_line, r4
    cmp r5, #0
    beq sec_progress_reboot
    mov r0, r5
    bl con_puts
    bl con_newline
    b sec_progress_reboot

.ltorg
.section .sec_ram.rodata, "a"
#ifdef SEC_END
.Lpostcache_ok:  .asciz "91B4 SEC END OK"
#else
.Lpostcache_ok:  .asciz "9150 POSTCACHE OK"
#endif
.Lstages:        .asciz "STAGES="
.Lsctlr:         .asciz "SCTLR="
.Lttbr0:         .asciz "TTBR0="
.Lttbcr:         .asciz "TTBCR="
.Ldacr:          .asciz "DACR="
.Lassert_line:   .asciz "SEC ASSERT LINE="

.section .data
.balign 4
.global sec_postcache_stages
sec_postcache_stages:
    .word 0
