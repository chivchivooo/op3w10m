.syntax unified
.arm
.section .text
.global sec_timed_fastboot
.global sec_timer_start_read
.global sec_timer_poll_read
.global sec_fastboot_call

// Matches the OnePlus 3 aboot backup. Its fastboot reboot-bootloader
// command passes 2 to 0x91D3B46C. Its delay code uses a ticks-per-second
// value at 0x91E9B2EC and the latched low counter at 0x09850000.
.equ LK_REBOOT_ENTRY, 0x91D3B46C
.equ LK_REBOOT_CMD_TAIL, 0x91D45FCC
.equ LK_COUNTER_RATE, 0x91E9B2EC
.equ QTIMER_COUNT_LO, 0x09850000
#ifndef FASTBOOT_WAIT_SECONDS
#define FASTBOOT_WAIT_SECONDS 30
#endif
.equ PHOTO_SECONDS, FASTBOOT_WAIT_SECONDS

sec_timed_fastboot:
#ifdef OP3_BOOT_TRACE
    mov r0, #PHOTO_SECONDS
.global sec_timed_fastboot_for
sec_timed_fastboot_for:
    mov r8, r0
#endif
    ldr r4, =LK_REBOOT_ENTRY
    ldr r0, [r4]
    ldr r1, =0xE92D4030
    cmp r0, r1
    bne sec_fastboot_failed
    ldr r0, =LK_REBOOT_CMD_TAIL
    ldr r1, [r0]
    ldr r2, =0xE3A00002           // mov r0, #2
    cmp r1, r2
    bne sec_fastboot_failed
    ldr r1, [r0, #12]
    ldr r2, =0xEAFFD523           // b LK_REBOOT_ENTRY
    cmp r1, r2
    bne sec_fastboot_failed

    ldr r0, =LK_COUNTER_RATE
    ldr r0, [r0]
    cmp r0, #1024
    blo sec_fastboot_failed
    ldr r1, =100000000
    cmp r0, r1
    bhi sec_fastboot_failed
#ifdef OP3_BOOT_TRACE
    umull r5, r1, r0, r8
    cmp r1, #0                   // one counter wrap is the maximum interval
    bne sec_fastboot_failed
#else
    mov r1, #PHOTO_SECONDS
    mul r5, r0, r1                // at most 3e9 ticks, fits one wrap
#endif
    ldr r6, =QTIMER_COUNT_LO
    dsb sy                        // start after the last framebuffer commit
sec_timer_start_read:
    ldr r7, [r6]
sec_timer_poll_read:
    ldr r0, [r6]
    sub r0, r0, r7                // unsigned elapsed ticks across counter wrap
    cmp r0, r5
    blo sec_timer_poll_read

    mov r0, #2
sec_fastboot_call:
    blx r4
    // A successful restart never returns here.
sec_fastboot_failed:
    ldr r0, =str_fastboot_failed
    bl con_puts
    bl con_newline
    b sec_marker_idle

str_fastboot_failed: .asciz "LK FASTBOOT RETURN FAILED"
.ltorg
