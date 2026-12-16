.syntax unified
.arm
.section .sec_ram.text, "ax"

.equ SMEM_BASE, 0x86000000
.equ SMEM_SIZE, 0x200000
.equ SMEM_FIXED_END, 0x21C8
.equ SMEM_RAM_ITEM, 402
.equ RAM_HEADER_BYTES, 0x14

.macro ram_hex label, value
    ldr r0, =\label
    bl con_puts
    mov r0, \value
    bl con_puthex32
    bl con_newline
.endm

// Let SEC complete initialization only with the observed OnePlus layout.
.global sec_ram_layout_guard
sec_ram_layout_guard:
    ldr r0, =0x802101C8
    ldr r1, [r0]
    ldr r2, =SMEM_BASE
    cmp r1, r2
    bne sec_ram_bad_layout
    ldr r0, =0x802101D4
    ldr r1, [r0]
    ldr r2, =SMEM_BASE + 0x21C4
    cmp r1, r2
    bne sec_ram_bad_layout
    ldr r0, =0x802101B8
    ldr r1, [r0]
    cmp r1, #0
    cmpne r1, r2
    bne sec_ram_bad_layout
    bx lr

.global sec_ram_item_guard
sec_ram_item_guard:
    push {r4-r6, lr}
    ldr r0, =0x802101C0
    ldr r0, [r0]
    ldr r1, =SMEM_BASE + 0xD0
    cmp r0, r1
    bne sec_ram_bad_layout
    movw r1, #(SMEM_RAM_ITEM * 16)
    add r0, r0, r1
    ldm r0, {r1, r4-r6}
    cmp r1, #1
    popne {r4-r6, pc}            // Let the original lookup report NOT_FOUND.
    ram_hex .Loffset, r4
    ram_hex .Lsize, r5

    lsrs r6, r6, #2             // A nonzero auxiliary base uses a different region.
    bne sec_ram_aux_item
    tst r4, #3
    bne sec_ram_bad_range
    movw r0, #SMEM_FIXED_END
    cmp r4, r0
    blo sec_ram_bad_range
    cmp r4, #SMEM_SIZE
    bhs sec_ram_bad_range
    rsb r0, r4, #SMEM_SIZE
    cmp r5, r0
    bhi sec_ram_bad_range
    cmp r5, #RAM_HEADER_BYTES
    blo sec_ram_bad_range
    pop {r4-r6, pc}

// 5F38 returned to its original caller. Its two stack outputs are the
// header version and pointer. The native parser has checked both magic words.
#ifndef SEC_PRECACHE
.global sec_progress_done
sec_progress_done:
    mov r4, r0
    ldm sp, {r5, r6}
    ldr sp, =0x80007000
    ram_hex .Lstatus, r4
    ram_hex .Lpointer, r6
    cmp r4, #0
    bne sec_progress_reboot
    ram_hex .Lversion, r5
#endif
sec_ram_show_count:
.global sec_ram_count_read
sec_ram_count_read:
    ldr r6, [r6, #0x10]
    ram_hex .Lcount, r6
    b sec_progress_reboot

// The original version-zero path is fatal. Retain the validated header
// pointer before replacing its fatal call with a diagnostic and reboot.
.global sec_ram_legacy
sec_ram_legacy:
    ldr r6, [r4]
    ldr sp, =0x80007000
    ldr r0, =.Llegacy
    bl con_puts
    bl con_newline
    ram_hex .Lpointer, r6
    b sec_ram_show_count

.global sec_ram_bad_version
sec_ram_bad_version:
    ldr r0, =.Lbad_version
    b sec_ram_finish
sec_ram_bad_layout:
    ldr r0, =.Lbad_layout
    b sec_ram_finish
sec_ram_aux_item:
    ldr r0, =.Laux_item
    b sec_ram_finish
sec_ram_bad_range:
    ldr r0, =.Lbad_range
sec_ram_finish:
    ldr sp, =0x80007000
    bl con_puts
    bl con_newline
    b sec_progress_reboot

.ltorg
.section .sec_ram.rodata, "a"
.Loffset: .asciz "TOC OFFSET="
.Lsize: .asciz "TOC SIZE="
.Lstatus: .asciz "RAM STATUS="
.Lpointer: .asciz "RAM PTR="
.Lversion: .asciz "RAM VERSION="
.Lcount: .asciz "RAM COUNT="
.Llegacy: .asciz "RAM HEADER VERSION 0"
.Lbad_version: .asciz "SMEM MAJOR BAD"
.Lbad_layout: .asciz "SMEM LAYOUT UNEXPECTED"
.Laux_item: .asciz "RAM 402 AUX REGION"
.Lbad_range: .asciz "RAM 402 BAD RANGE"
