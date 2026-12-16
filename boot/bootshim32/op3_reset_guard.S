#include "op3_oobe_zoom.h"
#ifdef OP3_GUARD_BUGCHECK
#define OP3_BC_MAGIC     0x4B434742      /* 'BGCK' */
#define OP3_BC_MAX_RANGES 96
#define OP3_BC_STRIDE    2880            /* 720 x 4 bytes, OP3_GOP_720P */
#define OP3_BC_HEX_ORIGIN  (0x83400000 + 240 * OP3_BC_STRIDE + 36 * 4)
#endif
.syntax unified
#ifdef OP3_GUARD_BUGCHECK
// Position-independent address of a label at any distance (the blob is copied).
.macro BC_ADR reg, label
    ldr \reg, 91f
90:
    add \reg, pc, \reg
    b 92f
91:
    .word \label - (90b + 8)
92:
.endm
#endif
.arch_extension sec
.arm
#ifdef OP3_GUARD_DXE
.section .dxe_ext.text, "ax"
#else
.section .text
#endif
.balign 4

.global op3_reset_guard_start
op3_reset_guard_start:
    push {r4-r8, lr}
#ifdef OP3_GUARD_RESERVED
    mov r8, r1
    ldr r4, =op3_reset_guard_ready-op3_reset_guard_secondary
    add r4, r8, r4
#else
    ldr r4, =op3_reset_guard_ready
#endif
    mov r1, #0
    str r1, [r4]
    mcr p15, 0, r4, c7, c14, 1   // clean and invalidate the acknowledgement
    mov r3, r0                     // PSCI context ID: seconds until reset
    ldr r0, =0x84000003           // CPU_ON (SMC32)
#ifdef OP3_GUARD_CPU_FIXED
    movw r1, #OP3_GUARD_CPU_FIXED
#else
    mrc p15, 0, r1, c0, c0, 5
    and r1, r1, #0xff
    eor r1, r1, #1                // other core in the boot CPU's cluster
    mrc p15, 0, r2, c0, c0, 5
    and r2, r2, #0xff00
    orr r1, r1, r2
#endif
#ifdef OP3_GUARD_RESERVED
    mov r2, r8
#else
    ldr r2, =op3_reset_guard_secondary
#endif
    dsb sy
.global op3_reset_guard_cpu_on
op3_reset_guard_cpu_on:
    smc #0
    cmp r0, #0
    bne 2f
    mrc p15, 0, r5, c14, c0, 0
    lsr r5, r5, #2
    mrrc p15, 1, r6, r7, c14
1:
    mcr p15, 0, r4, c7, c6, 1
    dsb sy
    ldr r1, [r4]
    cmp r1, #1
    beq 2f
    mrrc p15, 1, r2, r3, c14
    sub r2, r2, r6
    cmp r2, r5
    blo 1b
    mvn r0, #0
2:
    pop {r4-r8, pc}

#ifdef OP3_GUARD_RESERVED
.balign 64
#endif
.global op3_reset_guard_secondary
op3_reset_guard_secondary:
    cpsid if
#if defined(OP3_GUARD_WIDE) && (defined(OP3_GUARD_UFS_AUDIT) || defined(OP3_GUARD_WATCHDOG_AUDIT))
#error "OP3_GUARD_WIDE supports only the plain and panel-kick guards"
#endif
    // OP3_GUARD_WIDE: the elapsed time is the full 64-bit counter difference
    // divided by 256 (75 kHz at 19.2 MHz). A 32-bit difference of the raw
    // counter wraps after 2^32/19.2 MHz = 223.7 s.
.global op3_reset_guard_frequency
op3_reset_guard_frequency:
    mrc p15, 0, r1, c14, c0, 0
#ifdef OP3_GUARD_WIDE
    lsr r1, r1, #8
#endif
    mul r3, r0, r1
.global op3_reset_guard_counter_start
op3_reset_guard_counter_start:
#ifdef OP3_GUARD_WIDE
    mrrc p15, 1, r2, r11, c14
#else
    mrrc p15, 1, r2, r1, c14
#endif
#if defined(OP3_GOP_OOBE_ZOOM)
    adr r14, op3_reset_guard_secondary
    ldr r12, =op3_reset_guard_ready-op3_reset_guard_secondary
    add r12, r14, r12
#elif defined(OP3_GUARD_RESERVED) && defined(OP3_GUARD_BUGCHECK)
    adr r14, op3_reset_guard_secondary
    ldr r12, =op3_reset_guard_ready-op3_reset_guard_secondary
    add r12, r14, r12
#elif defined(OP3_GUARD_RESERVED)
    adr r12, op3_reset_guard_ready
#else
    ldr r12, =op3_reset_guard_ready
#endif
    mov r1, #1
    str r1, [r12]
    mcr p15, 0, r12, c7, c10, 1
    dsb sy
#ifdef OP3_GUARD_BUGCHECK
#if !defined(OP3_GUARD_RESERVED) || !defined(OP3_GUARD_PANEL_KICK) || defined(OP3_GOP_OOBE_ZOOM)
#error "OP3_GUARD_BUGCHECK needs the reserved, non-zoom panel-kick guard"
#endif
    ldr r10, op3_bc_mbox_pa        // physical KeBugCheck2 mailbox (0 = disabled)
#endif
#ifdef OP3_GUARD_UFS_AUDIT
    // Sample after 8 s. The register checks are read-only and stop before
    // touching the UFS controller if the GCC domain or clocks are off.
    mrc p15, 0, r9, c14, c0, 0
    lsl r3, r9, #3
#endif
#ifdef OP3_GUARD_PANEL_KICK
    // LK configures a command-mode panel. Refresh a completed PP0 frame
    // at most 32 times per second while Windows uses the inherited GOP.
    mrc p15, 0, r9, c14, c0, 0
    lsr r9, r9, #5
#ifdef OP3_GUARD_WIDE
    lsr r9, r9, #8
#endif
    mov r4, r9
    ldr r6, =0x00901014
    ldr r7, =0x0090201C
#ifdef OP3_GOP_OOBE_ZOOM
    mov r5, r9                     // start copying after the first refresh interval
#endif
#endif
#ifdef OP3_GUARD_WATCHDOG_AUDIT
    // Sample APSS enable until 12 s. An enabled watchdog selects a reset at
    // 12 s, while a disabled watchdog selects 16 s. Never write its registers.
    mrc p15, 0, r1, c14, c0, 0
    mov r4, #12
    mul r4, r1, r4
    mov r5, #16
    mul r5, r1, r5
    ldr r6, =0x09830008
    mov r7, #0
    mov r8, #0
    lsr r9, r1, #2
    mov r3, r4
#endif
.global op3_reset_guard_counter_poll
op3_reset_guard_counter_poll:
    mrrc p15, 1, r0, r1, c14
#ifdef OP3_GUARD_WIDE
    subs r0, r0, r2
    sbc r1, r1, r11
    lsr r0, r0, #8
    orr r0, r0, r1, lsl #24
#else
    sub r0, r0, r2
#endif
#ifdef OP3_GUARD_PANEL_KICK
#if defined(OP3_GUARD_QUIET_AFTER) && !defined(OP3_GUARD_BUGCHECK)
    // Liveness probe: after OP3_GUARD_QUIET_AFTER seconds touch no peripheral
    // (no panel kick, no watcher, no mailbox scan); only the timer and the reset.
    ldr r1, =(OP3_GUARD_QUIET_AFTER * 32)
    mul r1, r9, r1
    cmp r0, r1
    bhs .Lquiet_skip
#endif
#ifdef OP3_GOP_OOBE_ZOOM
    cmp r0, r5
    blo op3_reset_guard_zoom_done
    // Synchronize scanout writes with MDP5 PP0_DONE so CPU 1 never overwrites
    // 0x83400000 mid-transfer; allow a 1 s safety fallback (r4) if PP0_DONE is clear.
    ldr r1, [r6]
    tst r1, #0x100
    bne op3_reset_guard_zoom_copy
    cmp r0, r4
    blo op3_reset_guard_zoom_done
.global op3_reset_guard_zoom_copy
op3_reset_guard_zoom_copy:
    // The guard runs with no stack (cpsid if). Timer state stays in r2-r5, r9, r11;
    // stash elapsed r0 in sp and reload constant MMIO bases r6/r7 after copy.
    mov sp, r0
    ldr r8, =OP3_ZOOM_SCANOUT_BASE
    adr r12, .Lzoom_y_map
.Lzoom_row:
    ldrh r1, [r12], #2
    tst r1, #0x8000                 // flag marks rows in the enlarged footer
    bic r1, r1, #0x8000
    movw r14, #OP3_ZOOM_FB_STRIDE
    ldr r10, =OP3_ZOOM_FB_BASE
    mla r10, r1, r14, r10
    bne .Lzoom_footer
    // 2x2 box filter using ARMv7 uhadd8: averages (2x,y),(2x+1,y),(2x,y+1),(2x+1,y+1)
    // per 8-bit channel so ClearType subpixel-antialiased text stays neutral white.
    add r6, r10, r14
    mov r14, #OP3_ZOOM_WIDTH
.Lzoom_full_width:
    ldr r0, [r10], #4
    ldr r1, [r10], #4
    uhadd8 r0, r0, r1
    ldr r1, [r6], #4
    ldr r7, [r6], #4
    uhadd8 r1, r1, r7
    uhadd8 r0, r0, r1
    str r0, [r8], #4
    subs r14, r14, #1
    bne .Lzoom_full_width
    b .Lzoom_next_row
.Lzoom_footer:
    add r10, r10, #(180 * 4)        // center 360 source pixels in the left button
    mov r14, #(OP3_ZOOM_WIDTH / 2)
.Lzoom_left:
    ldr r1, [r10], #4
    str r1, [r8], #4
    subs r14, r14, #1
    bne .Lzoom_left
    ldr r1, [r10, #(180 * 4)]       // preserve the separator between the two buttons
    str r1, [r8, #-4]
    add r10, r10, #(360 * 4)        // reach the center 360 pixels of the right button
    mov r14, #(OP3_ZOOM_WIDTH / 2)
.Lzoom_right:
    ldr r1, [r10], #4
    str r1, [r8], #4
    subs r14, r14, #1
    bne .Lzoom_right
.Lzoom_next_row:
    add r8, r8, #(OP3_ZOOM_STRIDE - OP3_ZOOM_WIDTH * 4)
    ldr r1, =(OP3_ZOOM_SCANOUT_BASE + OP3_ZOOM_STRIDE * OP3_ZOOM_HEIGHT)
    cmp r8, r1
    blo .Lzoom_row
    dsb sy
    mov r0, sp
    ldr r6, =0x00901014
    ldr r7, =0x0090201C
    mov r1, #0x100
    str r1, [r6, #4]
    dsb sy
    mov r1, #1
    str r1, [r7]
    dsb sy
    add r5, r0, r9, lsl #1          // next update after 62.5 ms
    add r4, r0, r9, lsl #5          // 1 s PP0_DONE safety fallback
.global op3_reset_guard_zoom_done
op3_reset_guard_zoom_done:
#else
#ifdef OP3_GUARD_DEATHWATCH
    // Reset early on the first change of a watched clock/power register:
    // delay = 1 s x (index + 1), see .Ldw_table. Snapshot taken on the first pass.
.global op3_dw_begin
op3_dw_begin:
    ldr r1, .Ldw_flag
    cmp r1, #1
    beq 9f                         // already triggered
    BC_ADR r5, .Ldw_table
    BC_ADR r8, .Ldw_snap
    mov r10, #0
6:
    ldr r1, [r5], #4               // address (0 ends the table)
    cmp r1, #0
    beq 7f
    ldr r12, [r5], #4              // mask
    ldr r1, [r1]
    and r1, r1, r12
    ldr r12, .Ldw_flag
    cmp r12, #0
    streq r1, [r8]                 // first pass: snapshot
    beq 5f
    ldr r12, [r8]
    cmp r1, r12
    bne 8f
5:
    add r8, r8, #4
    add r10, r10, #1
    b 6b
7:
    mov r1, #2                     // snapshot taken
    BC_ADR r5, .Ldw_flag
    str r1, [r5]
    b 9f
8:
    // r1 = new value, r12 = old value, r10 = index, r5 -> mask of the entry
    BC_ADR r8, .Ldw_info
    str r10, [r8, #4]
    str r12, [r8, #8]
    str r1, [r8, #12]
    ldr r1, [r5, #-8]              // address of the entry
    str r1, [r8, #16]
    ldr r1, =OP3_BC_MAGIC          // the mailbox painter shows .Ldw_info
    str r1, [r8]
    BC_ADR r5, op3_bc_mbox_pa
    str r8, [r5]
    mov r1, #1
    BC_ADR r5, .Ldw_flag
    str r1, [r5]
    mov r1, #(6 * 32)              // reset 6 s later
    mul r1, r9, r1
    add r3, r0, r1
9:
    ldr r10, op3_bc_mbox_pa
.global op3_dw_end
op3_dw_end:
#endif
    cmp r0, r4
    blo 5f
    add r4, r0, r9
#ifdef OP3_GUARD_BUGCHECK
#ifdef OP3_GUARD_QUIET_AFTER
    // After OP3_GUARD_QUIET_AFTER seconds, stop touching framebuffer/MDSS unless
    // a KeBugCheck2 mailbox ('BGCK') is detected in RAM.
    ldr r1, =(OP3_GUARD_QUIET_AFTER * 32)
    mul r1, r9, r1
    cmp r0, r1
    bhs op3_bc_beacon_back
#endif
    b op3_bc_beacon
.global op3_bc_beacon_back
op3_bc_beacon_back:
    cmp r10, #0
    beq op3_bc_back
    ldr r1, [r10]
    ldr r5, =OP3_BC_MAGIC
    cmp r1, r5
    beq op3_bc_draw
    // Windows moves ntoskrnl after ExitBootServices: about once a second scan
    // the UEFI RAM ranges for the mailbox (page offset 0x100: magic, ~magic at +28).
    ldr r1, .Lbc_scan_next
    cmp r0, r1
    bhs op3_bc_scan
.global op3_bc_back
op3_bc_back:
#ifdef OP3_GUARD_QUIET_AFTER
    // In quiet mode, skip MDP5 panel kick unless a bugcheck was painted.
    cmp r10, #0
    beq 10f
    ldr r1, [r10]
    ldr r5, =OP3_BC_MAGIC
    cmp r1, r5
    beq 11f
10:
    ldr r1, =(OP3_GUARD_QUIET_AFTER * 32)
    mul r1, r9, r1
    cmp r0, r1
    bhs .Lquiet_skip
11:
#endif
#endif
    ldr r1, [r6]
    tst r1, #0x100
    beq 5f
    mov r1, #0x100
    str r1, [r6, #4]
    dsb sy
    mov r1, #1
    str r1, [r7]
    dsb sy
5:
.Lquiet_skip:
#endif
#endif
#ifdef OP3_GUARD_WATCHDOG_AUDIT
    cmp r0, r8
    blo 2f
    ldr r10, [r6]
    orr r7, r7, r10
    add r8, r0, r9
2:
#endif
    cmp r0, r3
    blo op3_reset_guard_counter_poll
#ifdef OP3_GUARD_UFS_AUDIT
    ldr r6, =0x00375004          // GCC UFS GDSCR, AXI CBCR, AHB CBCR
    mov r5, #10
    ldr r0, [r6]
    tst r0, #0x80000000
    beq 3f
    mov r5, #13
    ldr r0, [r6, #4]
    ldr r1, [r6, #8]
    orr r0, r0, r1
    tst r0, #0x80000000
    bne 3f
    ldr r6, =0x00624000
    mov r5, #16
    ldr r0, [r6, #0x34]          // HCE
    tst r0, #1
    beq 3f
    mov r5, #19
    ldr r0, [r6, #0x30]          // HCS.DevicePresent
    tst r0, #1
    beq 3f
    mov r5, #22
    ldr r0, [r6, #0x58]          // transfer request doorbell
    cmp r0, #0
    movne r5, #25
3:
    mul r3, r9, r5
4:
    mrrc p15, 1, r0, r1, c14
    sub r0, r0, r2
    cmp r0, r3
    blo 4b
#endif
#ifdef OP3_GUARD_WATCHDOG_AUDIT
    tst r7, #1
    bne op3_reset_guard_reset
1:
    mrrc p15, 1, r0, r1, c14
    sub r0, r0, r2
    cmp r0, r5
    blo 1b
#endif
op3_reset_guard_reset:
    ldr r0, =0x84000009           // SYSTEM_RESET
.global op3_reset_guard_system_reset
op3_reset_guard_system_reset:
    smc #0
2:
    wfi
    b 2b
#ifdef OP3_GUARD_BUGCHECK
    // A KeBugCheck2 hook stored code, P1..P4 and LR at [r10+4..+24] and 256 bytes
    // of *P1 at [r10+0x20]. Reset at most 40 s later; paint them (white on red)
    // into the 720x1280 GOP framebuffer before each kick.
    // 64x64 beacon at (600,60), blinking with bit 16 of the 75 kHz count:
    // blue = no mailbox, green = armed, red = bug check, yellow = other value.
.global op3_bc_beacon
op3_bc_beacon:
    BC_ADR lr, .Lbc_save
    stmia lr, {r0-r12}
    ldr r1, =0xFF0000FF
    cmp r10, #0
    beq 1f
    ldr r2, [r10]
    ldr r1, =0xFF00C000
    cmp r2, #0
    beq 1f
    ldr r1, =0xFFE00000
    ldr r3, =OP3_BC_MAGIC
    cmp r2, r3
    ldrne r1, =0xFFE0E000
1:
    tst r0, #0x10000
    bicne r1, r1, #0xFF000000
    lsrne r1, r1, #2
    orrne r1, r1, #0xFF000000
    ldr r2, =(0x83400000 + 60 * OP3_BC_STRIDE + 600 * 4)
    mov r3, #64
2:
    mov r4, #64
    mov r5, r2
3:
    str r1, [r5], #4
    subs r4, r4, #1
    bne 3b
    add r2, r2, #OP3_BC_STRIDE
    subs r3, r3, #1
    bne 2b
    dsb sy
    BC_ADR lr, .Lbc_save
    ldmia lr, {r0-r12}
    b op3_bc_beacon_back
.ltorg
.global op3_bc_scan
op3_bc_scan:
    BC_ADR lr, .Lbc_save
    stmia lr, {r0-r12}
    lsl r1, r9, #5                 // next scan in 1 s
    add r1, r1, r0
    BC_ADR r2, .Lbc_scan_next
    str r1, [r2]
    ldr r7, =OP3_BC_MAGIC
    mvn r8, r7
    BC_ADR r11, op3_bc_ranges
    ldr r12, [r11], #4             // range count
1:
    subs r12, r12, #1
    bmi 4f
    ldmia r11!, {r2, r3}           // [start, end), page aligned
2:
    cmp r2, r3
    bhs 1b
    ldr r4, [r2, #0x100]
    cmp r4, r7
    bne 3f
    ldr r4, [r2, #0x11C]
    cmp r4, r8
    bne 3f
    add r2, r2, #0x100
    BC_ADR r1, op3_bc_mbox_pa
    str r2, [r1]
    b 4f
3:
    add r2, r2, #0x1000
    b 2b
4:
    BC_ADR lr, .Lbc_save
    ldmia lr, {r0-r12}
    ldr r10, op3_bc_mbox_pa
    b op3_bc_back
.ltorg
.macro BC_GLYPH scale
    // r2 = glyph, r3 = cell origin; clobbers r0, r1, r4, r7, r9, lr
    mov r7, #0
3:
    ldrb r4, [r2, r7]
    mov r9, #0                     // glyph column, LSB is leftmost
4:
    lsr r1, r4, r9
    tst r1, #1
    ldrne r0, =0xFF009000
    ldreq r0, =0xFF000000
    ldr r1, =(\scale * OP3_BC_STRIDE)
    mul r1, r7, r1
    add r1, r1, r3
    mov lr, #(\scale * 4)
    mla r1, r9, lr, r1
    mov lr, #\scale
5:
    .set .Lbc_k, 0
    .rept \scale
    str r0, [r1, #.Lbc_k]
    .set .Lbc_k, .Lbc_k + 4
    .endr
    add r1, r1, #OP3_BC_STRIDE
    subs lr, lr, #1
    bne 5b
    add r9, r9, #1
    cmp r9, #8
    blo 4b
    add r7, r7, #1
    cmp r7, #8
    blo 3b
.endm

.global op3_bc_draw
op3_bc_draw:
    ldr r1, [r10]
    ldr r5, =OP3_BC_MAGIC
    cmp r1, r5
    bne 7f
    mov r1, #1280                  // bug check: reset 40 s (1280 refresh intervals) later
    mul r1, r9, r1
    add r1, r1, r0
    cmp r1, r3
    movlo r3, r1
7:
    BC_ADR lr, .Lbc_save
    stmia lr, {r0-r12}
    BC_ADR r11, .Lbc_font
    // Mailbox words 1..108 as hex (3x glyphs), three words per 28-pixel line:
    // code P1 P2 / P3 P4 LR / ~magic *P1[0] *P1[1] / *P1[2] *P1[3] stack[0] ...
    ldr r12, =OP3_BC_HEX_ORIGIN    // line origin
    mov r8, #1                     // word index
1:
    ldr r5, [r10, r8, lsl #2]
    sub r1, r8, #1                 // column = (index - 1) % 3
2:
    cmp r1, #3
    subhs r1, r1, #3
    bhs 2b
    mov r2, #(9 * 3 * 8 * 4)
    mul r1, r1, r2
    add r1, r1, r12
    BC_ADR r2, .Lbc_cur
    str r1, [r2]
    mov r6, #0                     // digit
6:
    lsl r1, r6, #2
    rsb r1, r1, #28
    lsr r2, r5, r1
    and r2, r2, #15
    BC_ADR r1, .Lbc_hex
    ldrb r2, [r1, r2]
    sub r2, r2, #0x20
    add r2, r11, r2, lsl #3
    BC_ADR r1, .Lbc_cur
    ldr r3, [r1]
    mov r1, #(3 * 8 * 4)
    mla r3, r6, r1, r3
    BC_GLYPH 3
    add r6, r6, #1
    cmp r6, #8
    blo 6b
    sub r1, r8, #1
2:
    cmp r1, #3
    subhs r1, r1, #3
    bhs 2b
    cmp r1, #2
    ldreq r1, =(28 * OP3_BC_STRIDE)
    addeq r12, r12, r1
    add r8, r8, #1
#ifdef OP3_BC_TREE_TRACE
    cmp r8, #112                  // display the four QcTree words at 0x1b0..0x1bc
#else
    cmp r8, #109
#endif
    blo 1b
    dsb sy
    BC_ADR lr, .Lbc_save
    ldmia lr, {r0-r12}
    b op3_bc_back
.ltorg
.balign 4
.Lbc_cur:
    .word 0
.Lbc_hex:
    .ascii "0123456789ABCDEF"
.balign 4
.Lbc_font:                         // font8x8_basic U+0020..U+007F, LSB leftmost
    .byte 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
    .byte 0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00
    .byte 0x36,0x36,0x00,0x00,0x00,0x00,0x00,0x00
    .byte 0x36,0x36,0x7F,0x36,0x7F,0x36,0x36,0x00
    .byte 0x0C,0x3E,0x03,0x1E,0x30,0x1F,0x0C,0x00
    .byte 0x00,0x63,0x33,0x18,0x0C,0x66,0x63,0x00
    .byte 0x1C,0x36,0x1C,0x6E,0x3B,0x33,0x6E,0x00
    .byte 0x06,0x06,0x03,0x00,0x00,0x00,0x00,0x00
    .byte 0x18,0x0C,0x06,0x06,0x06,0x0C,0x18,0x00
    .byte 0x06,0x0C,0x18,0x18,0x18,0x0C,0x06,0x00
    .byte 0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00
    .byte 0x00,0x0C,0x0C,0x3F,0x0C,0x0C,0x00,0x00
    .byte 0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x06
    .byte 0x00,0x00,0x00,0x3F,0x00,0x00,0x00,0x00
    .byte 0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x00
    .byte 0x60,0x30,0x18,0x0C,0x06,0x03,0x01,0x00
    .byte 0x3E,0x63,0x73,0x7B,0x6F,0x67,0x3E,0x00
    .byte 0x0C,0x0E,0x0C,0x0C,0x0C,0x0C,0x3F,0x00
    .byte 0x1E,0x33,0x30,0x1C,0x06,0x33,0x3F,0x00
    .byte 0x1E,0x33,0x30,0x1C,0x30,0x33,0x1E,0x00
    .byte 0x38,0x3C,0x36,0x33,0x7F,0x30,0x78,0x00
    .byte 0x3F,0x03,0x1F,0x30,0x30,0x33,0x1E,0x00
    .byte 0x1C,0x06,0x03,0x1F,0x33,0x33,0x1E,0x00
    .byte 0x3F,0x33,0x30,0x18,0x0C,0x0C,0x0C,0x00
    .byte 0x1E,0x33,0x33,0x1E,0x33,0x33,0x1E,0x00
    .byte 0x1E,0x33,0x33,0x3E,0x30,0x18,0x0E,0x00
    .byte 0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x00
    .byte 0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x06
    .byte 0x18,0x0C,0x06,0x03,0x06,0x0C,0x18,0x00
    .byte 0x00,0x00,0x3F,0x00,0x00,0x3F,0x00,0x00
    .byte 0x06,0x0C,0x18,0x30,0x18,0x0C,0x06,0x00
    .byte 0x1E,0x33,0x30,0x18,0x0C,0x00,0x0C,0x00
    .byte 0x3E,0x63,0x7B,0x7B,0x7B,0x03,0x1E,0x00
    .byte 0x0C,0x1E,0x33,0x33,0x3F,0x33,0x33,0x00
    .byte 0x3F,0x66,0x66,0x3E,0x66,0x66,0x3F,0x00
    .byte 0x3C,0x66,0x03,0x03,0x03,0x66,0x3C,0x00
    .byte 0x1F,0x36,0x66,0x66,0x66,0x36,0x1F,0x00
    .byte 0x7F,0x46,0x16,0x1E,0x16,0x46,0x7F,0x00
    .byte 0x7F,0x46,0x16,0x1E,0x16,0x06,0x0F,0x00
    .byte 0x3C,0x66,0x03,0x03,0x73,0x66,0x7C,0x00
    .byte 0x33,0x33,0x33,0x3F,0x33,0x33,0x33,0x00
    .byte 0x1E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00
    .byte 0x78,0x30,0x30,0x30,0x33,0x33,0x1E,0x00
    .byte 0x67,0x66,0x36,0x1E,0x36,0x66,0x67,0x00
    .byte 0x0F,0x06,0x06,0x06,0x46,0x66,0x7F,0x00
    .byte 0x63,0x77,0x7F,0x7F,0x6B,0x63,0x63,0x00
    .byte 0x63,0x67,0x6F,0x7B,0x73,0x63,0x63,0x00
    .byte 0x1C,0x36,0x63,0x63,0x63,0x36,0x1C,0x00
    .byte 0x3F,0x66,0x66,0x3E,0x06,0x06,0x0F,0x00
    .byte 0x1E,0x33,0x33,0x33,0x3B,0x1E,0x38,0x00
    .byte 0x3F,0x66,0x66,0x3E,0x36,0x66,0x67,0x00
    .byte 0x1E,0x33,0x07,0x0E,0x38,0x33,0x1E,0x00
    .byte 0x3F,0x2D,0x0C,0x0C,0x0C,0x0C,0x1E,0x00
    .byte 0x33,0x33,0x33,0x33,0x33,0x33,0x3F,0x00
    .byte 0x33,0x33,0x33,0x33,0x33,0x1E,0x0C,0x00
    .byte 0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00
    .byte 0x63,0x63,0x36,0x1C,0x1C,0x36,0x63,0x00
    .byte 0x33,0x33,0x33,0x1E,0x0C,0x0C,0x1E,0x00
    .byte 0x7F,0x63,0x31,0x18,0x4C,0x66,0x7F,0x00
    .byte 0x1E,0x06,0x06,0x06,0x06,0x06,0x1E,0x00
    .byte 0x03,0x06,0x0C,0x18,0x30,0x60,0x40,0x00
    .byte 0x1E,0x18,0x18,0x18,0x18,0x18,0x1E,0x00
    .byte 0x08,0x1C,0x36,0x63,0x00,0x00,0x00,0x00
    .byte 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF
    .byte 0x0C,0x0C,0x18,0x00,0x00,0x00,0x00,0x00
    .byte 0x00,0x00,0x1E,0x30,0x3E,0x33,0x6E,0x00
    .byte 0x07,0x06,0x06,0x3E,0x66,0x66,0x3B,0x00
    .byte 0x00,0x00,0x1E,0x33,0x03,0x33,0x1E,0x00
    .byte 0x38,0x30,0x30,0x3e,0x33,0x33,0x6E,0x00
    .byte 0x00,0x00,0x1E,0x33,0x3f,0x03,0x1E,0x00
    .byte 0x1C,0x36,0x06,0x0f,0x06,0x06,0x0F,0x00
    .byte 0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x1F
    .byte 0x07,0x06,0x36,0x6E,0x66,0x66,0x67,0x00
    .byte 0x0C,0x00,0x0E,0x0C,0x0C,0x0C,0x1E,0x00
    .byte 0x30,0x00,0x30,0x30,0x30,0x33,0x33,0x1E
    .byte 0x07,0x06,0x66,0x36,0x1E,0x36,0x67,0x00
    .byte 0x0E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00
    .byte 0x00,0x00,0x33,0x7F,0x7F,0x6B,0x63,0x00
    .byte 0x00,0x00,0x1F,0x33,0x33,0x33,0x33,0x00
    .byte 0x00,0x00,0x1E,0x33,0x33,0x33,0x1E,0x00
    .byte 0x00,0x00,0x3B,0x66,0x66,0x3E,0x06,0x0F
    .byte 0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x78
    .byte 0x00,0x00,0x3B,0x6E,0x66,0x06,0x0F,0x00
    .byte 0x00,0x00,0x3E,0x03,0x1E,0x30,0x1F,0x00
    .byte 0x08,0x0C,0x3E,0x0C,0x0C,0x2C,0x18,0x00
    .byte 0x00,0x00,0x33,0x33,0x33,0x33,0x6E,0x00
    .byte 0x00,0x00,0x33,0x33,0x33,0x1E,0x0C,0x00
    .byte 0x00,0x00,0x63,0x6B,0x7F,0x7F,0x36,0x00
    .byte 0x00,0x00,0x63,0x36,0x1C,0x36,0x63,0x00
    .byte 0x00,0x00,0x33,0x33,0x33,0x3E,0x30,0x1F
    .byte 0x00,0x00,0x3F,0x19,0x0C,0x26,0x3F,0x00
    .byte 0x38,0x0C,0x0C,0x07,0x0C,0x0C,0x38,0x00
    .byte 0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00
    .byte 0x07,0x0C,0x0C,0x38,0x0C,0x0C,0x07,0x00
    .byte 0x6E,0x3B,0x00,0x00,0x00,0x00,0x00,0x00
    .byte 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
.balign 4
.Lbc_save:
    .space 13 * 4
.Lbc_scan_next:
    .word 0
#ifdef OP3_GUARD_DEATHWATCH
.Ldw_flag:
    .word 0                        // 0: no snapshot, 2: armed, 1: triggered
.balign 4
.Ldw_table:                        // address, mask
    .word 0x00352000, 0xFFFFFFFF   // 0 GCC_APCS_GPLL_ENA_VOTE
    .word 0x00352004, 0xFFFFFFFF   // 1 GCC_APCS_CLOCK_BRANCH_ENA_VOTE
    .word 0x00352008, 0xFFFFFFFF   // 2 GCC_APCS_CLOCK_BRANCH_ENA_VOTE_1
    .word 0x00375008, 0x00000001   // 3 GCC_UFS_AXI_CBCR enable
    .word 0x0037500C, 0x00000001   // 4 GCC_UFS_AHB_CBCR enable
    .word 0x00309000, 0x00000001   // 5 GCC_MMSS_NOC_CFG_AHB_CBCR enable
    .word 0x00375004, 0x80000000   // 6 GCC UFS GDSC PWR_ON
    .word 0x0102A004, 0x00000003   // 7 TLMM GPIO26 (panel VDDI enable) in/out
    .word 0x0102A000, 0x000007FF   // 8 TLMM GPIO26 cfg
    .word 0x01018004, 0x00000003   // 9 TLMM GPIO8 (panel reset) in/out
    .word 0x01018000, 0x000007FF   // 10 TLMM GPIO8 cfg
    .word 0x00381008, 0x00000001   // 11 GCC_AGGRE0_SNOC_AXI_CBCR enable
    .word 0x0038100C, 0x00000001   // 12 GCC_AGGRE0_CNOC_AHB_CBCR enable
    .word 0x008C2304, 0x80000000   // 14 MMSS MDSS GDSC PWR_ON
    .word 0x008C5024, 0x00000001   // 16 MMSS_MMAGIC_AHB_CBCR enable
    .word 0x008C2308, 0x00000001   // 19 MMSS_MDSS_AHB_CBCR enable
    .word 0x008C2310, 0x00000001   // 20 MMSS_MDSS_AXI_CBCR enable
    .word 0
.Ldw_snap:
    .space 17 * 4
.Ldw_info:                         // BGCK, index, old, new, address
    .space 0x1C0
#endif
.global op3_bc_mbox_pa
op3_bc_mbox_pa:
    .word 0
.global op3_bc_ranges
op3_bc_ranges:
    .word 0                        // count, then OP3_BC_MAX_RANGES [start, end) pairs
    .space OP3_BC_MAX_RANGES * 8
#endif
.ltorg
#ifdef OP3_GOP_OOBE_ZOOM
.balign 4
.Lzoom_y_map:
    .set .Lzoom_y, 0
    .rept OP3_ZOOM_HEIGHT
        .if .Lzoom_y < OP3_ZOOM_FOOTER_OUT
            .short (2 * .Lzoom_y * OP3_ZOOM_FOOTER_FIRST / OP3_ZOOM_FOOTER_OUT)
        .elseif .Lzoom_y < OP3_ZOOM_FOOTER_END
            .short (0x8000 | (2 * OP3_ZOOM_FOOTER_FIRST + (2 * (.Lzoom_y - OP3_ZOOM_FOOTER_OUT) * (OP3_ZOOM_FOOTER_END - OP3_ZOOM_FOOTER_FIRST) / (OP3_ZOOM_FOOTER_END - OP3_ZOOM_FOOTER_OUT))))
        .else
            .short (2 * .Lzoom_y)
        .endif
        .set .Lzoom_y, .Lzoom_y + 1
    .endr
#endif

#if defined(OP3_GUARD_RESERVED)
    // Keep the copied code and its acknowledgement in a single reserved page.
#elif defined(OP3_GUARD_DXE)
.section .dxe_ext.data, "aw"
#else
.section .data
#endif
.balign 64
.global op3_reset_guard_ready
op3_reset_guard_ready:
    .word 0
    .balign 64
#ifdef OP3_GUARD_RESERVED
.global op3_reset_guard_blob_end
op3_reset_guard_blob_end:
#endif
