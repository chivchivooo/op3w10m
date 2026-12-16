.syntax unified
.arm
.section .sec_ram.text, "ax"

.macro pc_hex label, value
    ldr r0, =\label
    bl con_puts
    mov r0, \value
    bl con_puthex32
    bl con_newline
.endm

// Reached at 0x802090B8 right before EarlyCacheInit(MemoryBase, MemorySize).
// R0 = MemoryBase, R1 = MemorySize.
.global sec_progress_done
sec_progress_done:
    mov r4, r0
    mov r5, r1
    ldr sp, =0x80007000
    ldr r0, =.Lprecache_ok
    bl con_puts
    bl con_newline
    pc_hex .Lmem_base, r4
    pc_hex .Lmem_size, r5

    ldr r0, =0x8021023C
    ldr r6, [r0]
    pc_hex .Lram_entries, r6

    cmp r6, #4
    movhi r6, #4
    mov r7, #0
    ldr r8, =0x80210B20
1:
    cmp r7, r6
    bhs sec_progress_reboot
    mov r0, #'P'
    bl con_putc
    add r0, r7, #'0'
    bl con_putc
    mov r0, #' '
    bl con_putc

    // Base u64 at [r8, #0x20], Size u64 at [r8, #0x28].
    ldr r9, [r8, #0x24]
    and r0, r9, #0xF
    cmp r0, #10
    addlo r0, r0, #'0'
    addhs r0, r0, #('A' - 10)
    bl con_putc
    mov r0, #':'
    bl con_putc
    ldr r0, [r8, #0x20]
    bl con_puthex32
    mov r0, #' '
    bl con_putc

    ldr r9, [r8, #0x2C]
    and r0, r9, #0xF
    cmp r0, #10
    addlo r0, r0, #'0'
    addhs r0, r0, #('A' - 10)
    bl con_putc
    mov r0, #':'
    bl con_putc
    ldr r0, [r8, #0x28]
    bl con_puthex32
    bl con_newline

    add r8, r8, #0x48
    add r7, r7, #1
    b 1b

// Trap DebugAssert(FileName=r0, LineNumber=r1, Description=r2).
.global sec_precache_assert
sec_precache_assert:
    mov r4, r1
    mov r5, r2
    ldr sp, =0x80007000
    pc_hex .Lassert_line, r4
    cmp r5, #0
    beq sec_progress_reboot
    mov r0, r5
    bl con_puts
    bl con_newline
    b sec_progress_reboot

.ltorg
.section .sec_ram.rodata, "a"
.Lprecache_ok:   .asciz "90B8 PRECACHE OK"
.Lmem_base:      .asciz "MEM BASE="
.Lmem_size:      .asciz "MEM SIZE="
.Lram_entries:   .asciz "RAM ENTRIES="
.Lassert_line:   .asciz "SEC ASSERT LINE="
