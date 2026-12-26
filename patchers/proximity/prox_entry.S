    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits
    .balign 4

    .global _prox_vec_reg_server
    .global _prox_vec_io_write
    .global _prox_vec_rx_cb
    .global _prox_vec_io_read
    .global prox_get_state

    /* Fixed 4-entry jump vector at RVA 0x00012000 (VA 0x00412000) */
    .thumb_func
_prox_vec_reg_server:
    b.w     hook_reg_server     /* +0x00: called from 0x00401e78 (replaces bl 0x405ef8) */
    .thumb_func
_prox_vec_io_write:
    b.w     hook_io_write       /* +0x04: called from 0x0040db34 (replaces bl 0x402eac) */
    .thumb_func
_prox_vec_rx_cb:
    b.w     hook_rx_cb          /* +0x08: called from 0x004013f8 (replaces bl 0x4048bc) */
    .thumb_func
_prox_vec_io_read:
    b.w     hook_io_read        /* +0x0c: called from 0x0040da2c (replaces bl 0x4048bc) */

    /*
     * hook_reg_server(r0=service, r1=addr, r2=xport)
     * 6 regs pushed (24 B) -> maintains 8-byte AAPCS stack alignment.
     */
    .thumb_func
hook_reg_server:
    push    {r0, r1, r2, r3, r4, lr}
    bl      prox_on_reg_server
    pop     {r0, r1, r2, r3, r4, lr}
    b.w     orig_reg_server

    /*
     * hook_io_write(r0=client, r1=dest_addr, r2=qmi_buf, r3=qmi_len)
     * 6 regs pushed (24 B) -> maintains 8-byte AAPCS stack alignment.
     */
    .thumb_func
hook_io_write:
    push    {r0, r1, r2, r3, r4, lr}
    bl      prox_on_tx
    pop     {r0, r1, r2, r3, r4, lr}
    b.w     orig_core_send

    /*
     * hook_rx_cb(r0=&msg, r1=qmi_buf, r2=len)
     * At call site 0x004013f8 in rx_cb, r5 = file_ctx and [r5 + 4] = client.
     */
    .thumb_func
hook_rx_cb:
    ldr     r3, [r5, #4]
    b.w     hook_rx_common

    /*
     * hook_io_read(r0=&msg, r1=qmi_buf, r2=len)
     * At call site 0x0040da2c in EvtIoRead, r4 = file_ctx and [r4 + 4] = client.
     */
    .thumb_func
hook_io_read:
    ldr     r3, [r4, #4]
    b.w     hook_rx_common

    /*
     * hook_rx_common(r0=&msg, r1=qmi_buf, r2=len, r3=client)
     * 4 regs pushed (16 B) -> maintains 8-byte AAPCS stack alignment.
     */
    .thumb_func
hook_rx_common:
    push    {r4, r5, r6, lr}
    mov     r4, r1              /* r4 = qmi_buf (out_buf + 8) */
    mov     r5, r3              /* r5 = client */
    bl      orig_packet_read    /* r0 = actual_len */
    mov     r6, r0              /* preserve actual_len */
    mov     r0, r5              /* client */
    mov     r1, r4              /* qmi_buf */
    mov     r2, r6              /* actual_len */
    bl      prox_on_rx
    mov     r0, r6              /* return exact actual_len */
    pop     {r4, r5, r6, pc}

    /*
     * Position-independent PC-relative pointer to prox_state_t in .data BSS (VA 0x0040B600).
     * Zero base relocations needed; works at ANY ASLR load base.
     */
    .balign 4
    .thumb_func
prox_get_state:
    ldr.w   r0, .Lstate_off
    .balign 4
.Lstate_pc:
    add     r0, pc
    bx      lr
    .balign 4
.Lstate_off:
    .word   (prox_state_va - (.Lstate_pc + 4))
