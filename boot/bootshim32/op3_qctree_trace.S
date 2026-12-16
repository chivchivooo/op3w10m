#include "op3_qctree_trace.h"

// Copied into the checked QcTree .text padding. Record errors while preserving
// both original paths through Qualcomm's tracing and return code.
.syntax unified
.arch armv7-a
.thumb
.section .dxe_ext.rodata, "a"
.balign 4
.global op3_tree_trace_start, op3_tree_trace_end
.global op3_tree_trace_init_return, op3_tree_trace_connect, op3_tree_trace_connect_return
op3_tree_trace_start:
    str r3, [sp, #4]
    push {r0, r1}
    ldr r0, .Linit_record
.Linit_anchor:
    add r0, pc
    str r3, [r0]
    str r4, [r0, #4]
    pop {r0, r1}
    movs r3, #0
op3_tree_trace_init_return:
    b.w .

.balign 4
op3_tree_trace_connect:
    str r4, [sp, #8]
    str r3, [sp]
    push {r0, r1}
    ldr r0, .Lconnect_record
.Lconnect_anchor:
    add r0, pc
    ldr r1, [sp, #12]
    str r1, [r0, #8]
    str r4, [r0, #12]
    pop {r0, r1}
    nop
op3_tree_trace_connect_return:
    b.w .

.balign 4
.Linit_record:
    .word OP3_TREE_TRACE_RECORD - OP3_TREE_TRACE_CODE - (.Linit_anchor - op3_tree_trace_start + 4)
.Lconnect_record:
    .word OP3_TREE_TRACE_RECORD - OP3_TREE_TRACE_CODE - (.Lconnect_anchor - op3_tree_trace_start + 4)
op3_tree_trace_end:
