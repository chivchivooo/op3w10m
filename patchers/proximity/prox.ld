orig_reg_server  = 0x00405EF9; /* Thumb entry of ipc_router_db_register_server */
orig_core_send   = 0x00402EAD; /* Thumb entry of ipc_router_core_send */
orig_packet_read = 0x004048BD; /* Thumb entry of ipc_router_packet_read */
prox_state_va    = 0x0040B600; /* Unused zero-init BSS inside non-paged .data */

SECTIONS {
    . = 0x00412000;
    .prox : {
        *(.text.entry)
        *(.text .text.*)
        *(.rodata .rodata.*)
    }
    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.attributes*)
        *(.comment*)
        *(.note*)
        *(.eh_frame*)
    }
}
