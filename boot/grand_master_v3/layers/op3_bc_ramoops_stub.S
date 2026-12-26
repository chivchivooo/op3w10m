    .syntax unified
    .arch armv7-a
    .arch_extension sec
    .thumb
    .section .dxe_ext.rodata, "a", %progbits
    .align 2
    .global op3_bc_ramoops_stub
    .global op3_bc_ramoops_anchor
    .global op3_bc_ramoops_lit
    .global op3_bc_pon_phys
    .global op3_bc_ramoops_end

op3_bc_ramoops_stub:
    cpsid   if
    /* Locate mbox in ntoskrnl .data tail (nt + 0x21C100) using r12 only */
    ldr     r12, op3_bc_ramoops_lit
op3_bc_ramoops_anchor:
    add     r12, pc

    /* Atomic first-CPU latch in [mbox] without touching sp (uses callee-saved r4..r6) */
    mov     r4, r12
0:
    ldrex   r5, [r4]
    cbz     r5, 1f
20:
    wfi
    b       20b
1:
    movs    r5, #1
    strex   r6, r5, [r4]
    cmp     r6, #0
    bne     0b
    dmb     sy

    /* Save 16 words at mbox + 0x10..0x4C:
     *   [0]=Code(r0) [1]=P1(r1) [2]=P2(r2) [3]=P3(r3)
     *   [4]=P4([sp,#0]) [5]=TrapFrame([sp,#4]) [6]=LR [7]=SP
     *   [8]=CPSR [9]=MPIDR [10..15]=stack[2..7]
     * Plus extra v2 slots in mbox + 0x50..0xDF:
     *   +0x50=clr1  +0x54=clr2  +0x58=msg_len  +0x60..0xDF=msg[0..127] */
    adds    r4, #0x10
    stmia   r4!, {r0, r1, r2, r3}
    ldr     r0, [sp, #0]
    ldr     r1, [sp, #4]
    mov     r2, lr
    mov     r3, sp
    stmia   r4!, {r0, r1, r2, r3}
    mrs     r0, cpsr
    mrc     p15, 0, r1, c0, c0, 5
    ldr     r2, [sp, #8]
    ldr     r3, [sp, #12]
    stmia   r4!, {r0, r1, r2, r3}
    add     r0, sp, #16
    ldmia   r0, {r0, r1, r2, r3}
    stmia   r4!, {r0, r1, r2, r3}
    movs    r0, #0
    movs    r1, #0
    movs    r2, #0
    stmia   r4!, {r0, r1, r2}       /* zero clr1 (+0x50), clr2 (+0x54), msg_len (+0x58) */

    /* Phase 1: Walk up to 2 caller frames via fp = stack[4] ([mbox + 0x40])
     * BEFORE touching any PTE, so fp/prev_fp/P1 pages can never collide with target_va.
     * In KeBugCheckEx callers (e.g. qcpep8996!0x459B8C PepBugCheck), stack[4] is
     * PepBugCheck's saved fp ({prev_fp, caller_lr}). Every read is guarded by
     * 4-byte alignment + VA >= 0x80000000 + ATS1CPR (PAR[0] == 0). */
    ldr     r4, [r12, #0x40]        /* fp1 = stack[4] */
    add.w   r6, r12, #0x50          /* &mbox.clr1 */
    movs    r7, #2
fp_loop:
    tst     r4, #3
    bne     fp_done
    mov     r0, r4
    bl      ats1_ok
    cbnz    r0, fp_done
    adds    r0, r4, #4
    bl      ats1_ok
    cbnz    r0, fp_done
    ldr     r5, [r4, #4]            /* saved LR */
    stmia   r6!, {r5}               /* clr1 then clr2 */
    ldr     r4, [r4, #0]            /* prev_fp */
    subs    r7, #1
    bne     fp_loop
fp_done:

    /* Phase 2: On BugCheck 0x14B (SOC_SUBSYSTEM_FAILURE), safely copy up to 128
     * printable ASCII bytes (0x20..0x7E) from [P1 + 0x1C] into mbox + 0x60.
     * Validates: Code == 0x14B, (P1 & 3) == 0, P1 >= 0x80000000, ATS1CPR valid
     * for BOTH P1 and P1 + 0x9F (covers entire 0xA0-byte struct across page boundary
     * and rejects 32-bit wraparound), and [P1] == 0x00010000. */
    ldr     r0, [r12, #0x10]        /* Code */
    movw    r1, #0x014B
    cmp     r0, r1
    bne     msg_done
    ldr     r4, [r12, #0x14]        /* P1 */
    tst     r4, #3
    bne     msg_done
    mov     r0, r4
    bl      ats1_ok
    cbnz    r0, msg_done
    add     r0, r4, #0x9F
    bl      ats1_ok
    cbnz    r0, msg_done
    ldr     r0, [r4, #0]
    cmp     r0, #0x10000
    bne     msg_done
    adds    r4, #0x1C               /* src = P1 + 0x1C */
    add.w   r5, r12, #0x60          /* dst = mbox + 0x60 */
    movs    r6, #128                /* max 128 ASCII chars (0x1C..0x9B <= 0x9F) */
    movs    r7, #0                  /* copied length */
msg_loop:
    ldrb    r0, [r4], #1
    cbz     r0, msg_store
    cmp     r0, #0x20
    blo     msg_next
    cmp     r0, #0x7E
    bhi     msg_next
    strb    r0, [r5], #1
    adds    r7, #1
msg_next:
    subs    r6, #1
    bne     msg_loop
msg_store:
    str     r7, [r12, #0x58]        /* mbox + 0x58 = msg_len */
msg_done:

    /* Phase 3: Scan kernel PDEs 0xC0300800..0xC0300FFC (VA 0x80000000..0xFFFFFFFF,
     * skipping PDE 0x300 = PTE self-map 0xC0000000..0xC03FFFFF) for a valid,
     * accessed, writable, non-LargePage L2 table ((pde & 0x0612) == 0x0012). */
    movw    r5, #0x0800
    movt    r5, #0xC030
    add     r6, r5, #0x0800
    mov     r8, sp
    lsr     r8, r8, #12             /* forbidden page: SP */
    mov     r9, pc
    lsr     r9, r9, #12             /* forbidden page: PC */
    lsr     r10, r12, #12           /* forbidden page: mbox */

2:
    cmp     r5, r6
    bhs.w   9f
    ldmia   r5!, {r0}
    movw    r1, #0x0612
    ands    r0, r1
    cmp     r0, #0x12
    bne     2b

    /* pde_va = r5 - 4; pde_idx = (pde_va - 0xC0300000) >> 2; skip 0x300 */
    subs    r0, r5, #4
    ubfx    r0, r0, #2, #10
    cmp     r0, #0x300
    beq     2b
    mov.w   r7, #0xC0000000
    add     r7, r7, r0, lsl #12
    add     r11, r7, #0x1000

3:
    cmp     r7, r11
    bhs     2b
    ldmia   r7!, {r4}
    lsrs    r4, #2                  /* Carry = bit 1 (Valid) */
    bcc     3b
    /* candidate pte_va = r7 - 4; page_idx = (pte_va - 0xC0000000) >> 2 */
    subs    r0, r7, #4
    ubfx    r1, r0, #2, #20
    cmp     r1, r8
    beq     3b
    cmp     r1, r9
    beq     3b
    cmp     r1, r10
    beq     3b

    /* Found! r5 = pte_va, r6 = target_va */
    mov     r5, r0
    lsls    r6, r1, #12

    /* 1. Remap target_va -> 0xAC000000 (ramoops_mem), Normal WB PL1 RW (0x093) */
    mov.w   r0, #0xAC000000
    orr     r0, r0, #0x093
    bl      remap

    /* Write persistent_ram_buffer sig="DBGC" (start & size filled after formatting) */
    movw    r0, #0x4244
    movt    r0, #0x4347
    str     r0, [r6, #0]

    /* Copy ASCII prefix "====0.0-D\nOP3BC01 " to r2 = r6 + 12 */
    add     r2, r6, #12
    adr.w   r1, op3_bc_hdr_str
    bl      put_str

    /* Format 16 saved words (mbox+0x10..0x4C) as 8 uppercase hex chars + ' ' (last '\n') */
    add     r1, r12, #0x10
    movs    r7, #16
5:
    ldmia   r1!, {r3}
    bl      put_hex32
    movs    r0, #32                 /* ' ' */
    subs    r7, #1                  /* sets Z iff last word */
    it      eq
    moveq   r0, #10                 /* '\n' (in IT block: flags preserved!) */
    strb    r0, [r2], #1
    bne     5b

    /* Emit "CLR=<clr1>[ CLR2=<clr2>]\n" when clr1 != 0 or Code == 0x14B */
    ldr     r3, [r12, #0x50]        /* clr1 */
    cbnz    r3, emit_clr
    ldr     r0, [r12, #0x10]        /* Code */
    movw    r1, #0x014B
    cmp     r0, r1
    bne     skip_clr
emit_clr:
    adr.w   r1, op3_bc_clr_str      /* "CLR=" */
    bl      put_str
    bl      put_hex32               /* formats r3 = clr1 */
    ldr     r3, [r12, #0x54]        /* clr2 */
    cbz     r3, clr_nl
    adr.w   r1, op3_bc_clr2_str     /* " CLR2=" */
    bl      put_str
    bl      put_hex32               /* formats r3 = clr2 */
clr_nl:
    movs    r0, #10                 /* '\n' */
    strb    r0, [r2], #1
skip_clr:

    /* Emit "MSG=<ascii>\n" when msg_len != 0 */
    ldr     r7, [r12, #0x58]        /* msg_len */
    cbz     r7, skip_msg_out
    adr.w   r1, op3_bc_msg_str      /* "MSG=" */
    bl      put_str
    add.w   r1, r12, #0x60          /* mbox + 0x60 */
msg_out_loop:
    ldrb    r0, [r1], #1
    strb    r0, [r2], #1
    subs    r7, #1
    bne     msg_out_loop
    movs    r0, #10                 /* '\n' */
    strb    r0, [r2], #1
skip_msg_out:

    /* Finalize persistent_ram_buffer header: start = size = (r2 - r6) - 12 */
    sub.w   r0, r2, r6
    subs    r0, #12
    str     r0, [r6, #4]
    str     r0, [r6, #8]

    /* Clean & Invalidate D-cache for ramoops record (8 * 64 = 0x200 bytes) BEFORE SPMI */
    mov     r0, r6
    movs    r1, #8
7:
    mcr     p15, 0, r0, c7, c14, 1  /* DCCIMVAC */
    adds    r0, #64
    subs    r1, #1
    bne     7b
    dsb     sy

    /* 2. Set OnePlus 3 PM8994 PON_SOFT_RB_SPARE (PPID 0x0008, REG 0x8F):
     *    new = (old & ~0xFC) | 0x04  (reason=1 -> aboot RB_RECOVERY -> TWRP)
     *    Uses Windows ARM32 Device/SO PL1 RW PTE attr 0x097 (hal!0xD82A / MmMapIoSpaceEx). */
    ldr     r4, op3_bc_pon_phys
    cbz     r4, 9f

    /* 2a. Read current REG 0x8F via SPMI OBSRVR = pon_chnl_phys + 0x00800000 */
    add     r0, r4, #0x00800000
    orr     r0, r0, #0x097
    bl      remap                   /* returns r0 = 0 */
    str     r0, [r6, #4]            /* CH_CONFIG = 0 */
    movw    r0, #0x08F0
    movt    r0, #0x0800             /* EXT_READL (1<<27) | (0x8F<<4) | (1-1) */
    bl      spmi_poll
    ldr     r3, [r6, #0x18]         /* CH_RDATA0 */
    cmp     r0, #1                  /* STATUS == DONE? */
    it      ne
    movne   r3, #0                  /* fallback 0 on OBSRVR error */
    and     r3, r3, #0x03           /* preserve bits 1..0, clear bits 7..2 (~0xFC) */
    orr     r3, r3, #0x04           /* reason=1 (Recovery) << 2 = 0x04 */

    /* 2b. Write REG 0x8F via SPMI CHNLS = pon_chnl_phys */
    orr     r0, r4, #0x097
    bl      remap                   /* returns r0 = 0 */
    str     r0, [r6, #4]            /* CH_CONFIG = 0 */
    str     r3, [r6, #0x10]         /* CH_WDATA0 */
    dsb     sy
    movw    r0, #0x08F0             /* EXT_WRITEL (0<<27) | (0x8F<<4) | (1-1) */
    bl      spmi_poll
    dsb     sy

9:
    /* 3. Warm PSCI SYSTEM_RESET -> aboot reads PON 0x8F=0x04 -> TWRP with ramoops intact */
    movw    r0, #0x0009
    movt    r0, #0x8400
    smc     #0
8:
    wfi
    b       8b

/* Helper: check VA r0 >= 0x80000000 and PL1-readable via ATS1CPR.
 * Returns r0 = 0 if readable, 1 if fault/invalid. Clobbers r0, flags only. */
ats1_ok:
    cmp     r0, #0x80000000
    blo     1f
    mcr     p15, 0, r0, c7, c8, 0   /* ATS1CPR */
    isb
    mrc     p15, 0, r0, c7, c4, 0   /* PAR */
    ands    r0, r0, #1
    bx      lr
1:
    movs    r0, #1
    bx      lr

/* Helper: format r3 as 8 uppercase hex chars to [r2]++, clobbers r0, r3, r4.
 * Uses only single-instruction ARMv8-clean IT block (zero deprecated multi-insn ITE). */
put_hex32:
    movs    r4, #8
1:
    lsrs    r0, r3, #28
    lsls    r3, r3, #4
    adds    r0, #48                 /* 0..9 -> '0'..'9', 10..15 -> 58..63 */
    cmp     r0, #58
    it      hs
    addhs   r0, #7                  /* 58..63 -> 'A'..'F' (65..70) */
    strb    r0, [r2], #1
    subs    r4, #1
    bne     1b
    bx      lr

/* Helper: copy NUL-terminated string r1 to [r2]++, clobbers r0, r1 */
put_str:
    ldrb    r0, [r1], #1
    cbz     r0, 1f
    strb    r0, [r2], #1
    b       put_str
1:
    bx      lr

/* Helper: rewrite *r5 = r0, clean PTE line, TLBIALL + DSB + ISB; returns r0 = 0 */
remap:
    str     r0, [r5]
    mcr     p15, 0, r5, c7, c10, 1  /* DCCMVAC pte */
    dsb     sy
    movs    r0, #0
    mcr     p15, 0, r0, c8, c7, 0   /* TLBIALL */
    dsb     sy
    isb
    bx      lr

/* Helper: write CH_CMD=r0 at [r6,#0], bounded poll CH_STATUS([r6,#8]) -> r0 */
spmi_poll:
    str     r0, [r6, #0]
    dsb     sy
    movw    r1, #0xFFFF
10:
    ldr     r0, [r6, #8]
    cbnz    r0, 11f
    subs    r1, #1
    bne     10b
11:
    bx      lr

    .align 2
op3_bc_ramoops_lit:
    .word   0
op3_bc_pon_phys:
    .word   0
op3_bc_hdr_str:
    .asciz  "====0.0-D\nOP3BC01 "
op3_bc_clr_str:
    .asciz  "CLR="
op3_bc_clr2_str:
    .asciz  " CLR2="
op3_bc_msg_str:
    .asciz  "MSG="
    .align 2
op3_bc_ramoops_end:
