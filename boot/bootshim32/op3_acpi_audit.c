/* Report the ACPI configuration actually present when BDS starts BOOTARM. */
#include <stdint.h>

#define EXT __attribute__((section(".dxe_ext.text")))
#define EXT_RO __attribute__((section(".dxe_ext.rodata")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

static const uint32_t acpi_guid[] EXT_RO = {0xEB9D2D30,0x11D32D88,0x9000169A,0x4DC13F27};
static const uint32_t acpi2_guid[] EXT_RO = {0x8868E871,0x11D3E4F1,0x800022BC,0x81883CC7};
static const uint8_t *system_table EXT_RW = 0;
static const char title[] EXT_RO = "ACPI BDS";

extern void op3_boot_trace_card(const char *, uint32_t, uint32_t);
extern void op3_boot_trace_reboot(uint32_t seconds) __attribute__((noreturn));

static EXT uint32_t read32(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}

static EXT uint32_t mapped(const void *p, uint32_t length) {
    uint32_t address = (uint32_t)(uintptr_t)p;
    if (address < 0x40000000U || address > UINT32_MAX-length || !length) {
        return 0;
    }
    uint32_t sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    if ((sctlr & 1U) == 0U) {
        return 1;
    }
    uint32_t last = (address+length-1U) & ~4095U;
    for (uint32_t page = address & ~4095U; ; page += 4096U) {
        uint32_t par;
        __asm__ volatile("mcr p15, 0, %1, c7, c8, 0\n isb\n mrc p15, 0, %0, c7, c4, 0"
                         : "=r"(par) : "r"(page) : "memory");
        if (par & 1U) {
            return 0;
        }
        if (page == last) {
            return 1;
        }
    }
}

static EXT uint32_t same_guid(const uint32_t *a, const uint32_t *b) {
    return a[0]==b[0] && a[1]==b[1] && a[2]==b[2] && a[3]==b[3];
}

static EXT uint32_t checksum_ok(const uint8_t *p, uint32_t length) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < length; ++i) {
        sum += p[i];
    }
    return (sum & 0xFFU) == 0;
}

static EXT uint32_t table_length(const uint8_t *p) {
    if (!mapped(p, 36)) {
        return 0;
    }
    uint32_t length = read32(p+4);
    return length >= 36 && length <= 0x10000U && mapped(p,length) ? length : 0;
}

EXT void op3_acpi_audit_set_table(const uint8_t *table) {
    system_table = table;
}

EXT uint32_t op3_acpi_audit(uint32_t *details) {
    uint32_t flags = 0;
    *details = 0;
    if (!mapped(system_table, 72)) {
        return 0;
    }
    uint32_t tables = read32(system_table+64);
    const uint32_t *config = (const uint32_t *)(uintptr_t)read32(system_table+68);
    if (tables > 128 || !mapped(config, tables*20U)) {
        return 0;
    }
    const uint8_t *rsdp = 0;
    for (uint32_t i = 0; i < tables; ++i) {
        const uint32_t *entry = config+i*5U;
        if (same_guid(entry, acpi2_guid)) {
            flags |= 2U;
            rsdp = (const uint8_t *)(uintptr_t)entry[4];
        } else if (same_guid(entry, acpi_guid)) {
            flags |= 1U;
            if ((flags & 2U) == 0) {
                rsdp = (const uint8_t *)(uintptr_t)entry[4];
            }
        }
    }
    if (!mapped(rsdp,20) || read32(rsdp)!=0x20445352U || read32(rsdp+4)!=0x20525450U ||
        !checksum_ok(rsdp,20)) {
        return flags;
    }
    flags |= 4U;
    uint32_t root_address = read32(rsdp+16), stride = 4;
    if (rsdp[15] >= 2 && mapped(rsdp,36) && read32(rsdp+24) && !read32(rsdp+28)) {
        root_address = read32(rsdp+24);
        stride = 8;
    }
    const uint8_t *root = (const uint8_t *)(uintptr_t)root_address;
    uint32_t length = table_length(root);
    if (!length || !checksum_ok(root,length) ||
        read32(root) != (stride == 8 ? 0x54445358U : 0x54445352U)) {
        return flags;
    }
    flags |= 8U;
    if (stride == 8) {
        flags |= 0x10U;
    }
    uint32_t slots = (length-36U) >> (stride == 8 ? 3 : 2);
    *details = (slots & 0xFFU) << 16;
    for (uint32_t offset = 36; offset+stride <= length; offset += stride) {
        if (stride == 8 && read32(root+offset+4)) {
            continue;
        }
        const uint8_t *child = (const uint8_t *)(uintptr_t)read32(root+offset);
        uint32_t size = table_length(child);
        if (!size) {
            continue;
        }
        uint32_t tag = read32(child);
        uint32_t mask = tag == 0x43495041U ? 0x20U : tag == 0x50434146U ? 0x40U :
                        tag == 0x54445447U ? 0x80U : tag == 0x54525343U ? 0x100U : 0U;
        if (!mask) {
            continue;
        }
        flags |= mask;
        if (!checksum_ok(child,size)) {
            continue;
        }
        flags |= mask << 8;
        if (mask == 0x20U) {
            uint32_t cpus = 0, gic = 0;
            for (uint32_t rec = 44; rec+2U <= size; ) {
                uint32_t entry_size = child[rec+1];
                if (entry_size < 2 || rec+entry_size > size) {
                    break;
                }
                if (child[rec] == 11 && entry_size >= 16) {
                    cpus += read32(child+rec+12) & 1U;
                } else if (child[rec] == 12 && entry_size >= 21) {
                    gic = child[rec+20];
                }
                rec += entry_size;
            }
            *details |= (cpus & 0xFFU) << 24 | gic;
        }
    }
    return flags;
}

EXT void op3_acpi_audit_show(void) {
    uint32_t details;
    uint32_t flags = op3_acpi_audit(&details);
    op3_boot_trace_card(title, flags, details);
    op3_boot_trace_reboot(14U);
}

#ifdef OP3_WINDOWS_ACPI
typedef uint32_t (*allocate_pool_fn)(uint32_t, uint32_t, void **);
typedef uint32_t (*free_pool_fn)(void *);
typedef uint32_t (*allocate_pages_fn)(uint32_t, uint32_t, uint32_t, uint64_t *);
typedef uint32_t (*free_pages_fn)(uint64_t, uint32_t);
typedef uint32_t (*install_table_fn)(const uint32_t *, void *);

#define ACPI_BLOB(name) extern const uint8_t op3_acpi_##name[], op3_acpi_##name##_end[]
ACPI_BLOB(dsdt);
ACPI_BLOB(facp);
ACPI_BLOB(facs);
ACPI_BLOB(apic);
ACPI_BLOB(gtdt);
ACPI_BLOB(csrt);
#ifdef OP3_WIFI_ENABLE
ACPI_BLOB(mcfg);
#endif
#ifdef OP3_WINDOWS_OP3_UFS
ACPI_BLOB(ufs);
#endif

static EXT uint32_t length_of(const uint8_t *start, const uint8_t *end) {
    return (uint32_t)((uintptr_t)end-(uintptr_t)start);
}

static EXT void copy_bytes(uint8_t *dest, const uint8_t *src, uint32_t length) {
    for (uint32_t i = 0; i < length; ++i) {
        dest[i] = src[i];
    }
}

static EXT void put32(uint8_t *p, uint32_t value) {
    for (uint32_t i = 0; i < 4U; ++i) {
        p[i] = (uint8_t)(value >> (8U*i));
    }
}

static EXT void checksum_set(uint8_t *p, uint32_t size, uint32_t field) {
    p[field] = 0;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < size; ++i) {
        sum += p[i];
    }
    p[field] = (uint8_t)(0U-sum);
}

static EXT uint8_t *copy_table(uint8_t **cursor, const uint8_t *from, const uint8_t *end) {
    const uint32_t size = length_of(from,end);
    uint8_t *dest = *cursor;
    copy_bytes(dest,from,size);
    checksum_set(dest,size,9);
    *cursor += (size+7U)&~7U;
    return dest;
}

EXT uint32_t op3_acpi_install(const uint8_t *bs) {
    uint32_t details;
    // Keep an existing root with a valid FADT and MADT.
    if ((op3_acpi_audit(&details) & 0x6008U) == 0x6008U) {
        return 0;
    }
    allocate_pages_fn allocate_pages = *(allocate_pages_fn *)(bs+0x20U);
    free_pages_fn free_pages = *(free_pages_fn *)(bs+0x24U);
    allocate_pool_fn allocate_pool = *(allocate_pool_fn *)(bs+0x2CU);
    free_pool_fn free_pool = *(free_pool_fn *)(bs+0x30U);
    install_table_fn publish = *(install_table_fn *)(bs+0x6CU);

    uint8_t *pool = 0;
    uint32_t pool_size = 512U + length_of(op3_acpi_dsdt,op3_acpi_dsdt_end) +
                         length_of(op3_acpi_facp,op3_acpi_facp_end) +
                         length_of(op3_acpi_apic,op3_acpi_apic_end) +
                         length_of(op3_acpi_gtdt,op3_acpi_gtdt_end) +
                         length_of(op3_acpi_csrt,op3_acpi_csrt_end);
#ifdef OP3_WIFI_ENABLE
    pool_size += length_of(op3_acpi_mcfg,op3_acpi_mcfg_end);
#endif
#ifdef OP3_WINDOWS_OP3_UFS
    pool_size += length_of(op3_acpi_ufs,op3_acpi_ufs_end);
#endif
    uint32_t status = allocate_pool(9U,pool_size,(void **)&pool);   // ACPI reclaim memory
    if (status != 0U) {
        return status;
    }
    uint64_t facs_phys = UINT32_MAX;
    status = allocate_pages(1U,10U,1U,&facs_phys);                // page-aligned ACPI NVS
    if (status != 0U) {
        free_pool(pool);
        return status;
    }
    uint32_t facs_addr = (uint32_t)facs_phys;
    copy_bytes((uint8_t *)(uintptr_t)facs_addr,op3_acpi_facs,length_of(op3_acpi_facs,op3_acpi_facs_end));

    uint8_t *cursor = pool;
    uint8_t *dsdt = copy_table(&cursor,op3_acpi_dsdt,op3_acpi_dsdt_end);
    uint8_t *fadt = copy_table(&cursor,op3_acpi_facp,op3_acpi_facp_end);
    uint8_t *madt = copy_table(&cursor,op3_acpi_apic,op3_acpi_apic_end);
    uint8_t *gtdt = copy_table(&cursor,op3_acpi_gtdt,op3_acpi_gtdt_end);
#ifdef OP3_WIFI_ENABLE
    uint8_t *mcfg = copy_table(&cursor,op3_acpi_mcfg,op3_acpi_mcfg_end);
#endif
#ifndef OP3_WINDOWS_NO_QC_WATCHDOG
    uint8_t *csrt = copy_table(&cursor,op3_acpi_csrt,op3_acpi_csrt_end);
#endif
#ifdef OP3_WINDOWS_OP3_UFS
    uint8_t *ufs = copy_table(&cursor,op3_acpi_ufs,op3_acpi_ufs_end);
#endif
#if defined(OP3_WINDOWS_RESERVE_CPU) || defined(OP3_WINDOWS_OP3_GIC) || defined(OP3_WINDOWS_BOOT_CPU_ONLY) || defined(OP3_WINDOWS_NO_HP_MSI)
    uint32_t madt_size = read32(madt+4);
    for (uint32_t off = 44; off+2U <= madt_size; ) {
        uint32_t length = madt[off+1];
        if (length < 2 || off+length > madt_size) {
            break;
        }
        uint8_t *entry = madt+off;
#ifdef OP3_WINDOWS_NO_HP_MSI
        // The OnePlus DT uses a GICv3 ITS. The Elite x3 v2m frame is absent.
        if (entry[0] == 13) {
            for (uint32_t pos = off; pos+length < madt_size; ++pos) {
                madt[pos] = madt[pos+length];
            }
            madt_size -= length;
            put32(madt+4,madt_size);
            continue;
        }
#endif
        if (entry[0] == 11 && length >= 76 && read32(entry+72) == 0) {
            uint32_t mpidr = read32(entry+68);
#ifdef OP3_WINDOWS_OP3_GIC
            // MSM8996 GIC-500 uses 256 KiB frames, including VLPIs.
            if (mpidr == 0U || mpidr == 1U || mpidr == 0x100U || mpidr == 0x101U) {
                uint32_t index = ((mpidr >> 8) * 2U) + (mpidr & 1U);
                put32(entry+56,25);                                // maintenance PPI 9
                put32(entry+60,0x09C00000U+index*0x40000U);
                put32(entry+64,0);
            }
#endif
#ifdef OP3_WINDOWS_BOOT_CPU_ONLY
            if (mpidr != 0U) {
                put32(entry+12,0);
            }
#elif defined(OP3_WINDOWS_RESERVE_CPU)
            if (mpidr == 0x101U) {
                put32(entry+12,0);
            }
#endif
        }
#ifdef OP3_WINDOWS_OP3_GIC
        if (entry[0] == 12 && length >= 24) {
            entry[20] = 3;   // GIC-500 implements the GICv3 system registers.
        }
#endif
        off += length;
    }
    checksum_set(madt,madt_size,9);
#endif
#ifdef OP3_WINDOWS_OP3_TIMER
    // Stock OnePlus 3 DT: architected timer PPIs 13,14,11,10 are level-low.
    // GTDT's flags encode that as 2, and its EL2 timer uses GSIV 26.
    put32(gtdt+72,26);
    for (uint32_t off = 52; off <= 76; off += 8U) {
        put32(gtdt+off,2U);
    }
    checksum_set(gtdt,read32(gtdt+4),9);
#endif
#ifdef OP3_WINDOWS_ARCH_TIMER_ONLY
    // Keep the architecture PPIs and exclude the optional MMIO timer frame.
    put32(gtdt+4,96);
    put32(gtdt+88,0);
    put32(gtdt+92,0);
    checksum_set(gtdt,96,9);
#endif
    uint32_t dsdt_addr = (uint32_t)(uintptr_t)dsdt;
    put32(fadt+36,facs_addr);
    put32(fadt+40,dsdt_addr);
    put32(fadt+132,facs_addr);
    put32(fadt+136,0);
    put32(fadt+140,dsdt_addr);
    put32(fadt+144,0);
    checksum_set(fadt,read32(fadt+4),9);

    uint32_t tables[] = {(uint32_t)(uintptr_t)fadt,(uint32_t)(uintptr_t)madt,
                         (uint32_t)(uintptr_t)gtdt,
#ifdef OP3_WIFI_ENABLE
                         (uint32_t)(uintptr_t)mcfg,
#endif
#ifndef OP3_WINDOWS_NO_QC_WATCHDOG
                         (uint32_t)(uintptr_t)csrt,
#endif
#ifdef OP3_WINDOWS_OP3_UFS
                         (uint32_t)(uintptr_t)ufs,
#endif
    };
    const uint32_t count = sizeof(tables)/sizeof(tables[0]);
    const uint32_t rsdt_size = 36U+4U*count;
    const uint32_t xsdt_size = 36U+8U*count;
    uint8_t *rsdt = cursor, *xsdt = cursor+64, *rsdp = cursor+160;
    copy_bytes(rsdt,fadt,36);
    copy_bytes(xsdt,fadt,36);
    put32(rsdt,0x54445352U);
    put32(xsdt,0x54445358U);
    put32(rsdt+4,rsdt_size);
    put32(xsdt+4,xsdt_size);
    rsdt[8] = xsdt[8] = 1U;
    for (uint32_t i = 0; i < count; ++i) {
        put32(rsdt+36+4U*i,tables[i]);
        put32(xsdt+36+8U*i,tables[i]);
        put32(xsdt+40+8U*i,0);
    }
    checksum_set(rsdt,rsdt_size,9);
    checksum_set(xsdt,xsdt_size,9);
    for (uint32_t i = 0; i < 36U; ++i) {
        rsdp[i] = 0;
    }
    put32(rsdp,0x20445352U);
    put32(rsdp+4,0x20525450U);
    copy_bytes(rsdp+9,fadt+10,6);
    rsdp[15] = 2U;
    put32(rsdp+16,(uint32_t)(uintptr_t)rsdt);
    put32(rsdp+20,36U);
    put32(rsdp+24,(uint32_t)(uintptr_t)xsdt);
    checksum_set(rsdp,20U,8);
    checksum_set(rsdp,36U,32);

    status = publish(acpi2_guid,rsdp);
    if (status != 0U) {
        free_pages(facs_phys,1U);
        free_pool(pool);
    }
    return status;
}
#endif
