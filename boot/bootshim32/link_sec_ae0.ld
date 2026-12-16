ENTRY(_start)
SECTIONS
{
    . = 0x80008000;
    .text : { *(.text*) *(.rodata*) *(.data*) *(.bss*) }
    ASSERT(. <= 0x80009000, "SEC shim+console overflow")
    . = 0x80009000;
    .vec : { *(.vec*) *(.sec_ram*) }
    ASSERT(. <= 0x8000A000, "SEC vectors overflow")
    . = 0x8000A000;
    .fd_payload : { *(.fd_payload) }
    .dxe_ext : { *(.dxe_ext.rodata*) . = ALIGN(4); *(.dxe_ext.text*) *(.dxe_ext*) }
    _payload_end = .;
    ASSERT(fd_payload_start == 0x8000A000, "unexpected FD source")
    ASSERT(fd_payload_end - fd_payload_start == 0x180000, "FD size mismatch")
    ASSERT(_payload_end <= 0x80200000, "payload overlaps FD destination")

    /* Thumb BLX immediate uses Align(site+4, 4). */
    sec_thumb_pc = (sec_thumb_site + 4) & ~3;
    sec_thumb_disp = sec_ae0_marker - sec_thumb_pc;
    sec_thumb_s = (sec_thumb_disp >> 24) & 1;
    sec_thumb_j1 = 1 - (((sec_thumb_disp >> 23) + sec_thumb_s) & 1);
    sec_thumb_j2 = 1 - (((sec_thumb_disp >> 22) + sec_thumb_s) & 1);
    sec_thumb_patch = (0xF000 | (sec_thumb_s << 10) | ((sec_thumb_disp >> 12) & 0x3FF))
                    | ((0xC000 | (sec_thumb_j1 << 13) | (sec_thumb_j2 << 11)
                        | ((sec_thumb_disp >> 1) & 0x7FE)) << 16);
    ASSERT((sec_thumb_disp & 3) == 0, "Thumb BLX target is not word aligned")
    ASSERT(sec_ae0_marker >= sec_thumb_pc - 0x1000000 && sec_ae0_marker < sec_thumb_pc + 0x1000000,
           "Thumb BLX target is out of range")
    /DISCARD/ : { *(.comment) *(.note*) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }
}
