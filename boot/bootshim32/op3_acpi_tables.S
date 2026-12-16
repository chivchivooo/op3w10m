// Tables from the same Elite x3 PLAT image as the installed Windows BSP.
.section .dxe_ext.rodata, "a"
.macro table name, file
    .balign 8
    .global op3_acpi_\name
op3_acpi_\name:
    .incbin "\file"
    .global op3_acpi_\name\()_end
op3_acpi_\name\()_end:
.endm

#ifdef OP3_WINDOWS_MIN_DSDT
table dsdt, op3_minimal_dsdt.aml
#elif defined(OP3_WINDOWS_HP_UFS_DSDT)
table dsdt, op3_hp_ufs_dsdt.aml
#else
table dsdt, ../../w10m/ffu-extract/PLAT/ACPI/dsdt.aml
#endif
table facp, ../../w10m/ffu-extract/PLAT/ACPI/facp.acp
table facs, ../../w10m/ffu-extract/PLAT/ACPI/facs.acp
table apic, ../../w10m/ffu-extract/PLAT/ACPI/madt.acp
table gtdt, ../../w10m/ffu-extract/PLAT/ACPI/gtdt.acp
table csrt, ../../w10m/ffu-extract/PLAT/ACPI/csrt.acp
#ifdef OP3_WINDOWS_OP3_UFS
table ufs, op3_ufs.aml
#endif

#ifdef OP3_WIFI_ENABLE
// HP MCFG, narrowed to the RC0 allocation for segment 0, buses 0 and 1.
// copy_table() sets byte 9 after copying this 60-byte table into ACPI memory.
    .balign 8
    .global op3_acpi_mcfg
op3_acpi_mcfg:
    .ascii "MCFG"
    .long 60
    .incbin "../../w10m/ffu-extract/PLAT/ACPI/mcfg.acp", 8, 52
    .global op3_acpi_mcfg_end
op3_acpi_mcfg_end:
#endif
