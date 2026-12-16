#include "op3_qctree_trace.h"

// Copied into the zero tail of retail ntoskrnl .text. KeBugCheck2
// (RVA 0x122E34) branches here: store code, P1..P4 and the caller LR into a
// 0x120-byte mailbox in the zero tail of .data, clean it to PoC and stop this CPU.
// The reserved guard CPU reads the mailbox with its MMU off and paints it.
.syntax unified
.arch armv7-a
.thumb
.section .dxe_ext.rodata, "a"
.balign 4
.global op3_bc_stub
op3_bc_stub:
    cpsid if
    ldr.w r12, op3_bc_stub_lit       // mailbox - (anchor + 4), filled by op3_bc_prepare
.global op3_bc_stub_anchor
op3_bc_stub_anchor:
    add r12, pc
    ldr r4, [r12]                    // keep the first bug check: later ones are
    movw r5, #0x4742                 // usually 0x101 watchdogs from the other CPUs
    movt r5, #0x4B43                 // (this path never returns, r4/r5 are free)
    cmp r4, r5
    beq 1f
    str r0, [r12, #4]
    str r1, [r12, #8]
    str r2, [r12, #12]
    str r3, [r12, #16]
    ldr r0, [sp]
    str r0, [r12, #20]
    str lr, [r12, #24]
    movw r0, #0x4742
    movt r0, #0x4B43
    mvn r1, r0
    str r1, [r12, #28]               // ~magic: lets the guard find the moved image by scanning
    dsb sy
    str r0, [r12]
    dsb sy
    mcr p15, 0, r12, c7, c10, 1      // DCCMVAC: clean the mailbox line to PoC
    dsb sy
    // Dumps (each only from a kernel address):
    // Normal bugchecks: 16 bytes of *P1 at +0x20 and 384 bytes of stack at +0x30.
    // 0x101 (CLOCK_WATCHDOG_TIMEOUT): dump hung CPU's KPRCB (P3, 8 words at +0x20),
    // KPRCB->CurrentThread (+4, 16 words at +0x40), and top 76 words of
    // CurrentThread->InitialStack (+0x20) at +0x80 (InitialStack - 0x130 .. InitialStack).
    ldr r0, [r12, #4]
    movw r1, #0x101
    cmp r0, r1
    bne 6f
    ldr r4, [r12, #16]               // P3 = hung CPU's KPRCB
    cmp r4, #0x80000000
    blo 7f
    ldr r5, [r4, #4]                 // KPRCB->CurrentThread
    cmp r5, #0x80000000
    blo 7f
    ldr r1, [r5, #0x20]              // KTHREAD->InitialStack
    cmp r1, #0x80000000
    blo 7f
    sub r6, r1, #0x1200              // scan [InitialStack-0x560 .. InitialStack-0x1200]
    sub r1, r1, #0x560
    add r2, r12, #0x30
    movs r3, #96
8:
    cmp r1, r6
    blo 7f
    ldr r0, [r1], #-4
    tst r0, #1
    beq 8b
    lsrs r7, r0, #29                 // 0x80000000..0x9FFFFFFF => 4
    cmp r7, #4
    bne 8b
    str r0, [r2], #4
    subs r3, r3, #1
    bne 8b
    b 7f
6:
    ldr r1, [r12, #8]
    add r2, r12, #0x20
    mov r3, #4
    bl 4f
    mov r1, sp
    add r2, r12, #0x30
    mov r3, #96
    bl 4f
7:
    mov r3, r12
    mov r4, #7
3:
    mcr p15, 0, r3, c7, c10, 1
    add r3, r3, #64
    subs r4, r4, #1
    bne 3b
    dsb sy
    b 1f
4:                                   // copy r3 words from r1 to r2 if r1 >= 0x80000000
    cmp r1, #0x80000000
    it lo
    bxlo lr
5:
    ldr r0, [r1], #4
    str r0, [r2], #4
    subs r3, r3, #1
    bne 5b
    bx lr
1:
    wfi
    b 1b
.balign 4
.global op3_bc_stub_lit
op3_bc_stub_lit:
    .word 0
.global op3_bc_stub_end
op3_bc_stub_end:

#ifdef OP3_BC_WAIT_DIAG
// Observe the null-link path at KeWaitForSingleObject RVA 0x5D228.
// For bugcheck 0xA with P1=0, the existing *P1 display slots are unused.
.balign 4
.global op3_bc_wait_stub, op3_bc_wait_anchor, op3_bc_wait_lit
.global op3_bc_wait_resume, op3_bc_wait_end
op3_bc_wait_stub:
    cbnz r1, 1f
    push {r0, r3}
    ldr.w r3, op3_bc_wait_lit
op3_bc_wait_anchor:
    add r3, pc
    str r7, [r3, #0x20]          // dispatcher object
    ldr.w r1, [fp, #4]          // caller LR saved by the wait prologue
    str r1, [r3, #0x24]
    cmp.w r1, #0x80000000
    blo 2f
    bic.w r1, r1, #7            // keep both reads within the caller's page
    ldr r0, [r1]
    str r0, [r3, #0x28]
    ldr r0, [r1, #4]
    str r0, [r3, #0x2c]
#ifdef OP3_BC_TREE_TRACE
.global op3_bc_tree_capture
op3_bc_tree_capture:
    // At the verified QcTree wait return, recover its init error records.
    ldr r1, =OP3_TREE_WAIT_WORD1
    cmp r0, r1
    bne 2f
    ldr r0, [r3, #0x28]
    ldr r1, =OP3_TREE_WAIT_WORD0
    cmp r0, r1
    bne 2f
    ldr r1, [r3, #0x24]
    ubfx r0, r1, #0, #12
    movw r1, #((OP3_TREE_WAIT_RETURN & 0xfff) + 1)
    cmp r0, r1
    bne 2f
    ldr r1, [r3, #0x24]
    bic.w r1, r1, #7
    movw r0, #(OP3_TREE_TRACE_RECORD - OP3_TREE_WAIT_RETURN)
    add r1, r0
    ldr r0, [r1]
    str.w r0, [r3, #0x1b0]
    ldr r0, [r1, #4]
    str.w r0, [r3, #0x1b4]
    ldr r0, [r1, #8]
    str.w r0, [r3, #0x1b8]
    ldr r0, [r1, #12]
    str.w r0, [r3, #0x1bc]
#endif
2:
    mov.w r1, #0
    pop {r0, r3}
1:
    ldr r3, [r1]                // original instructions, including the fault
    cmp r3, r2
    .p2alignw 2, 0xbf00         // align the patched branch without changing flags
op3_bc_wait_resume:
    b.w .                       // filled with branch back by op3_bc_prepare
.balign 4
op3_bc_wait_lit:
    .word 0
.ltorg
op3_bc_wait_end:
#endif
