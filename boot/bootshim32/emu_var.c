/* Minimal freestanding in-RAM UEFI Variable Services for OnePlus 3 bring-up.
 * Replaces HP Elite x3's qcom.tz.uefisecapp-backed VariableDxe runtime calls.
 * Backing store lives at 0x80020000 (inside HLOS 1 BsCode RAM, freed after FD copy).
 */
#include <stdint.h>

#define EFI_SUCCESS           0x00000000U
#define EFI_INVALID_PARAMETER 0x80000002U
#define EFI_BUFFER_TOO_SMALL  0x80000005U
#define EFI_OUT_OF_RESOURCES  0x80000009U
#define EFI_NOT_FOUND         0x8000000EU

#define VAR_STORE_BASE        0x80020000U
#define VAR_STORE_MAGIC       0x56415231U
#define VAR_MAX_SLOTS         64U
#define VAR_MAX_NAME_CHARS    64U
#define VAR_MAX_DATA_BYTES    2048U

typedef struct {
    uint32_t d[4];
} efi_guid_t;

typedef struct {
    uint32_t used;
    uint32_t attrs;
    uint32_t name_chars; /* includes NUL terminator */
    uint32_t data_size;
    efi_guid_t guid;
    uint16_t name[VAR_MAX_NAME_CHARS];
    uint8_t data[VAR_MAX_DATA_BYTES];
} emu_var_slot_t;

typedef struct {
    uint32_t magic;
    uint32_t count;
    emu_var_slot_t slots[VAR_MAX_SLOTS];
} emu_var_store_t;

#define SEC_EXT __attribute__((section(".dxe_ext.text")))

static SEC_EXT emu_var_store_t *var_store(void) {
    emu_var_store_t *st = (emu_var_store_t *)VAR_STORE_BASE;
    if (st->magic != VAR_STORE_MAGIC) {
        st->magic = VAR_STORE_MAGIC;
        st->count = 0;
        for (uint32_t i = 0; i < VAR_MAX_SLOTS; i++) {
            st->slots[i].used = 0;
            __asm__ volatile("" ::: "memory");
        }
    }
    return st;
}

SEC_EXT void emu_var_reset(void) {
    volatile uint32_t *magic = (volatile uint32_t *)VAR_STORE_BASE;
    *magic = 0;
}

static SEC_EXT uint32_t u16_len_with_nul(const uint16_t *s) {
    uint32_t n = 0;
    while (n < VAR_MAX_NAME_CHARS) {
        if (s[n] == 0) {
            return n + 1;
        }
        n++;
    }
    return 0; /* too long */
}

static SEC_EXT int guid_eq(const efi_guid_t *a, const efi_guid_t *b) {
    return a->d[0] == b->d[0] && a->d[1] == b->d[1] &&
           a->d[2] == b->d[2] && a->d[3] == b->d[3];
}

static SEC_EXT int name_eq(const uint16_t *a, const uint16_t *b, uint32_t chars) {
    for (uint32_t i = 0; i < chars; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static SEC_EXT void copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        dst[i] = src[i];
        __asm__ volatile("" ::: "memory");
    }
}

static SEC_EXT int find_slot(emu_var_store_t *st, const uint16_t *name,
                             uint32_t chars, const efi_guid_t *guid) {
    for (uint32_t i = 0; i < VAR_MAX_SLOTS; i++) {
        emu_var_slot_t *s = &st->slots[i];
        if (s->used && s->name_chars == chars &&
            guid_eq(&s->guid, guid) && name_eq(s->name, name, chars)) {
            return (int)i;
        }
    }
    return -1;
}

SEC_EXT uint32_t emu_get_variable(
    const uint16_t *name,
    const efi_guid_t *guid,
    uint32_t *attributes,
    uint32_t *data_size,
    void *data
) {
    if (!name || !guid || !data_size || name[0] == 0) {
        return EFI_INVALID_PARAMETER;
    }
    uint32_t chars = u16_len_with_nul(name);
    if (chars == 0) {
        return EFI_NOT_FOUND;
    }
    emu_var_store_t *st = var_store();
    int idx = find_slot(st, name, chars, guid);
    if (idx < 0) {
        return EFI_NOT_FOUND;
    }
    emu_var_slot_t *s = &st->slots[idx];
    if (attributes) {
        *attributes = s->attrs;
    }
    if (*data_size < s->data_size) {
        *data_size = s->data_size;
        return EFI_BUFFER_TOO_SMALL;
    }
    if (s->data_size > 0 && !data) {
        return EFI_INVALID_PARAMETER;
    }
    *data_size = s->data_size;
    if (s->data_size > 0) {
        copy_bytes((uint8_t *)data, s->data, s->data_size);
    }
    return EFI_SUCCESS;
}

SEC_EXT uint32_t emu_get_next_variable_name(
    uint32_t *name_size,
    uint16_t *name,
    efi_guid_t *guid
) {
    if (!name_size || !name || !guid) {
        return EFI_INVALID_PARAMETER;
    }
    emu_var_store_t *st = var_store();
    uint32_t start = 0;
    if (name[0] != 0) {
        uint32_t chars = u16_len_with_nul(name);
        if (chars == 0) {
            return EFI_INVALID_PARAMETER;
        }
        int idx = find_slot(st, name, chars, guid);
        if (idx < 0) {
            return EFI_INVALID_PARAMETER;
        }
        start = (uint32_t)idx + 1;
    }
    for (uint32_t i = start; i < VAR_MAX_SLOTS; i++) {
        emu_var_slot_t *s = &st->slots[i];
        if (!s->used) {
            continue;
        }
        uint32_t need = s->name_chars * 2U;
        if (*name_size < need) {
            *name_size = need;
            return EFI_BUFFER_TOO_SMALL;
        }
        *name_size = need;
        copy_bytes((uint8_t *)name, (const uint8_t *)s->name, need);
        *guid = s->guid;
        return EFI_SUCCESS;
    }
    return EFI_NOT_FOUND;
}

SEC_EXT uint32_t emu_set_variable(
    const uint16_t *name,
    const efi_guid_t *guid,
    uint32_t attributes,
    uint32_t data_size,
    const void *data
) {
    if (!name || !guid || name[0] == 0) {
        return EFI_INVALID_PARAMETER;
    }
    if (data_size > 0 && !data) {
        return EFI_INVALID_PARAMETER;
    }
    uint32_t chars = u16_len_with_nul(name);
    if (chars == 0 || data_size > VAR_MAX_DATA_BYTES) {
        return EFI_OUT_OF_RESOURCES;
    }
    emu_var_store_t *st = var_store();
    int idx = find_slot(st, name, chars, guid);
    if (data_size == 0 || attributes == 0) {
        if (idx < 0) {
            return EFI_NOT_FOUND;
        }
        st->slots[idx].used = 0;
        if (st->count > 0) {
            st->count--;
        }
        return EFI_SUCCESS;
    }
    if (idx < 0) {
        for (uint32_t i = 0; i < VAR_MAX_SLOTS; i++) {
            if (!st->slots[i].used) {
                idx = (int)i;
                break;
            }
        }
        if (idx < 0) {
            return EFI_OUT_OF_RESOURCES;
        }
        st->count++;
    }
    emu_var_slot_t *s = &st->slots[idx];
    s->used = 1;
    s->attrs = attributes;
    s->name_chars = chars;
    s->data_size = data_size;
    s->guid = *guid;
    copy_bytes((uint8_t *)s->name, (const uint8_t *)name, chars * 2U);
    copy_bytes(s->data, (const uint8_t *)data, data_size);
    return EFI_SUCCESS;
}

#ifdef OP3_RTC_OFFSET
// Both clients add a seconds offset to the PM8994 count, epoch 1980-01-06.
// The Elite x3 DXE and the Windows PMIC driver use different vendor GUIDs.
// Populate only the resettable RAM variable store, never the RTC or flash.
static const uint16_t rtc_name[] __attribute__((section(".dxe_ext.rodata"))) =
    { 'R','T','C','I','n','f','o',0 };
static const efi_guid_t rtc_dxe __attribute__((section(".dxe_ext.rodata"))) =
    {{0x27abf055,0x4c26b1b8,0x8f744880,0xdfa2ba37}};
static const efi_guid_t rtc_win __attribute__((section(".dxe_ext.rodata"))) =
    {{0x882f8c2b,0x435f9646,0x08f2e58d,0xbdc180ff}};
static SEC_EXT void op3_seed_rtc(void) {
    // uint32 seconds, int16 timezone (UTC), uint8 valid, uint8 padding.
    uint32_t info[2] = {OP3_RTC_OFFSET, 0x00010000U};
    emu_set_variable(rtc_name, &rtc_dxe, 7U, sizeof(info), info);
    emu_set_variable(rtc_name, &rtc_win, 7U, sizeof(info), info);
}
#endif

SEC_EXT uint32_t emu_query_variable_info(
    uint32_t attributes,
    uint64_t *max_store,
    uint64_t *rem_store,
    uint64_t *max_var
) {
    (void)attributes;
    if (!max_store || !rem_store || !max_var) {
        return EFI_INVALID_PARAMETER;
    }
    emu_var_store_t *st = var_store();
    uint32_t free_slots = (st->count < VAR_MAX_SLOTS) ? (VAR_MAX_SLOTS - st->count) : 0;
    *max_store = (uint64_t)VAR_MAX_SLOTS * VAR_MAX_DATA_BYTES;
    *rem_store = (uint64_t)free_slots * VAR_MAX_DATA_BYTES;
    *max_var = VAR_MAX_DATA_BYTES;
    return EFI_SUCCESS;
}

#define LOG_RING_BASE         0x80060000U
#define LOG_RING_MAGIC        0x4C4F4731U
#define LOG_RING_LINES        28U
#define LOG_RING_COLS         96U

typedef struct {
    uint32_t magic;
    uint32_t head;
    uint32_t count;
    char lines[LOG_RING_LINES][LOG_RING_COLS];
} dxe_log_ring_t;

extern void con_init(void);
extern void con_puts(const char *s);
extern void con_newline(void);

SEC_EXT void dxe_log_reset(void) {
    dxe_log_ring_t *r = (dxe_log_ring_t *)LOG_RING_BASE;
    r->magic = LOG_RING_MAGIC;
    r->head = 0;
    r->count = 0;
}

SEC_EXT void dxe_log_record(const char *line) {
    dxe_log_ring_t *r = (dxe_log_ring_t *)LOG_RING_BASE;
    if (r->magic != LOG_RING_MAGIC) {
        r->magic = LOG_RING_MAGIC;
        r->head = 0;
        r->count = 0;
    }
    char *dst = r->lines[r->head];
    uint32_t i = 0;
    while (i < LOG_RING_COLS - 1 && line[i] != 0) {
        dst[i] = line[i];
        i++;
    }
    dst[i] = 0;
    r->head = (r->head + 1U) % LOG_RING_LINES;
    if (r->count < LOG_RING_LINES) {
        r->count++;
    }
}

SEC_EXT void dxe_log_replay(void) {
    dxe_log_ring_t *r = (dxe_log_ring_t *)LOG_RING_BASE;
    if (r->magic != LOG_RING_MAGIC || r->count == 0) {
        return;
    }
    con_init();
    uint32_t start = (r->count < LOG_RING_LINES) ? 0U : r->head;
    for (uint32_t i = 0; i < r->count; i++) {
        uint32_t idx = (start + i) % LOG_RING_LINES;
        con_puts(r->lines[idx]);
        con_newline();
    }
}

SEC_EXT uint32_t emu_var_success(void) {
    return EFI_SUCCESS;
}

static SEC_EXT int contains_ascii(const char *hay, const char *needle) {
    for (uint32_t i = 0; hay[i] != 0; i++) {
        uint32_t j = 0;
        while (needle[j] != 0 && hay[i + j] == needle[j]) {
            j++;
        }
        if (needle[j] == 0) {
            return 1;
        }
    }
    return 0;
}

static SEC_EXT void clean_dcache_line(uint32_t addr) {
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(addr) : "memory");
}

static SEC_EXT void sync_icache(void) {
    uint32_t zero = 0;
    __asm__ volatile(
        "dsb sy\n"
        "mcr p15, 0, %0, c7, c5, 0\n"
        "mcr p15, 0, %0, c7, c5, 6\n"
        "dsb sy\n"
        "isb sy\n"
        :: "r"(zero) : "memory"
    );
}

static const char msg_armcpu[] __attribute__((section(".dxe_ext.rodata"))) = "PATCHED ARMCPUDXE XP=0";
static const char msg_vardxe[] __attribute__((section(".dxe_ext.rodata"))) = "PATCHED VARIABLEDXE RAM-VAR";
static const char msg_serdxe[] __attribute__((section(".dxe_ext.rodata"))) = "STUBBED SERIALDXE (NO BLSP2)";
static const char msg_dispdxe[] __attribute__((section(".dxe_ext.rodata"))) = "HOOKED DISPLAYDXE -> OP3 GOP";
static const char msg_chgdxe[] __attribute__((section(".dxe_ext.rodata"))) = "STUBBED CHARGERDXE (HP PMIC)";
static const char msg_qcombds[] __attribute__((section(".dxe_ext.rodata"))) = "PATCHED QCOMBDS !ABIT";
static const char pat_armcpu[] __attribute__((section(".dxe_ext.rodata"))) = "ARMCPUDXE";
static const char pat_vardxe[] __attribute__((section(".dxe_ext.rodata"))) = "VARIABLEDXE";
static const char pat_serdxe[] __attribute__((section(".dxe_ext.rodata"))) = "SERIALDXE";
static const char pat_dispdxe[] __attribute__((section(".dxe_ext.rodata"))) = "DISPLAYDXE";
static const char pat_chgdxe[] __attribute__((section(".dxe_ext.rodata"))) = "CHARGERDXE";
static const char pat_qcombds[] __attribute__((section(".dxe_ext.rodata"))) = "QCOMBDS";
static const char pat_ebl[]    __attribute__((section(".dxe_ext.rodata"))) = "EBL.EFI";
static const char pat_allfail[] __attribute__((section(".dxe_ext.rodata"))) = "ALL OPTIONS FAILED";
static const char pat_noboot[]  __attribute__((section(".dxe_ext.rodata"))) = "COULD NOT FIND BOOTABLE";

SEC_EXT uint32_t dxe_should_stop(const char *line) {
    if (contains_ascii(line, pat_ebl) ||
        contains_ascii(line, pat_allfail) ||
        contains_ascii(line, pat_noboot)) {
        return 1;
    }
    return 0;
}

static SEC_EXT int stub_arm_entry_unsupported(uint32_t base, uint32_t ep_rva) {
    volatile uint32_t *ep = (volatile uint32_t *)(base + ep_rva);
    if (ep[0] == 0xE3500000U) {
        ep[0] = 0xE3A00003U; /* mov r0, #3 */
        ep[1] = 0xE3800102U; /* orr r0, r0, #0x80000000 (EFI_UNSUPPORTED) */
        ep[2] = 0xE12FFF1EU; /* bx lr */
        clean_dcache_line((uint32_t)&ep[0]);
        clean_dcache_line((uint32_t)&ep[2]);
        sync_icache();
        return 1;
    }
    return 0;
}

extern uint32_t op3_gop_entry(void *image_handle, uint8_t *system_table);

SEC_EXT const char *dxe_on_driver_loaded(uint32_t base, const char *line) {
    if (contains_ascii(line, pat_serdxe) && stub_arm_entry_unsupported(base, 0x844U)) {
        return msg_serdxe;
    }
    if (contains_ascii(line, pat_dispdxe)) {
        volatile uint32_t *ep = (volatile uint32_t *)(base + 0x9D4U);
        if (ep[0] == 0xE3500000U) {
            ep[0] = 0xE51FF004U; /* ldr pc, [pc, #-4] */
            ep[1] = (uint32_t)(uintptr_t)&op3_gop_entry;
            clean_dcache_line((uint32_t)&ep[0]);
            clean_dcache_line((uint32_t)&ep[1]);
            sync_icache();
            return msg_dispdxe;
        }
    }
    if (contains_ascii(line, pat_chgdxe) && stub_arm_entry_unsupported(base, 0x8CCU)) {
        return msg_chgdxe;
    }
    if (contains_ascii(line, pat_qcombds)) {
        volatile uint16_t *p = (volatile uint16_t *)(base + 0x5464U);
        volatile uint16_t *bm = (volatile uint16_t *)(base + 0xA170U);
        if (*p == 0xB12EU) {
            *p = 0xE005U; /* b +10 (skip HWConfigLib ASSERT(!ABit)) */
            clean_dcache_line((uint32_t)p);
        }
        if (bm[0] == 0xB5F0U && bm[1] == 0xB0CBU) {
            bm[0] = 0x2000U; /* movs r0, #0 */
            bm[1] = 0x4770U; /* bx lr (skip NULL BootModeMgmt deref) */
            clean_dcache_line((uint32_t)&bm[0]);
        }
        sync_icache();
        return msg_qcombds;
    }

    if (contains_ascii(line, pat_armcpu)) {
        volatile uint16_t *p1 = (volatile uint16_t *)(base + 0x752AU);
        volatile uint16_t *p2 = (volatile uint16_t *)(base + 0x72B8U);
        if (*p1 == 0x2712U) {
            *p1 = 0x2702U;
            clean_dcache_line((uint32_t)p1);
        }
        if (*p2 == 0xD018U) {
            *p2 = 0xD003U;
            clean_dcache_line((uint32_t)p2);
        }
        sync_icache();
        return msg_armcpu;
    }

    if (contains_ascii(line, pat_vardxe)) {
        volatile uint16_t *bl = (volatile uint16_t *)(base + 0x49FEU);
        if (bl[0] == 0xF7FDU && bl[1] == 0xFD11U) {
            bl[0] = 0x2000U; /* movs r0, #0 */
            bl[1] = 0x2000U; /* movs r0, #0 */
            clean_dcache_line((uint32_t)&bl[0]);
            clean_dcache_line((uint32_t)&bl[1]);

            uint32_t succ = (uint32_t)(uintptr_t)&emu_var_success;
            volatile uint32_t *slots[8] = {
                (volatile uint32_t *)(base + 0x4B1CU), /* ExitBootServices cb */
                (volatile uint32_t *)(base + 0x4B60U), /* SetVirtualAddressMap cb */
                (volatile uint32_t *)(base + 0x4B64U), /* GetVariable */
                (volatile uint32_t *)(base + 0x4B68U), /* GetNextVariableName */
                (volatile uint32_t *)(base + 0x4B6CU), /* SetVariable */
                (volatile uint32_t *)(base + 0x4B70U), /* QueryVariableInfo */
                (volatile uint32_t *)(base + 0x5C90U), /* FlushVariableNV */
                (volatile uint32_t *)(base + 0x5CA0U), /* QcomVariable fn */
            };
            uint32_t vals[8] = {
                succ,
                succ,
                (uint32_t)(uintptr_t)&emu_get_variable,
                (uint32_t)(uintptr_t)&emu_get_next_variable_name,
                (uint32_t)(uintptr_t)&emu_set_variable,
                (uint32_t)(uintptr_t)&emu_query_variable_info,
                succ,
                succ,
            };
            for (uint32_t i = 0; i < 8; i++) {
                *slots[i] = vals[i];
                clean_dcache_line((uint32_t)slots[i]);
            }
            emu_var_reset();
#ifdef OP3_RTC_OFFSET
            op3_seed_rtc();
#endif
            sync_icache();
            return msg_vardxe;
        }
    }
    return 0;
}
