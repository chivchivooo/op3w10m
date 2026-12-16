/* Repair the preinstalled MainOS Data mount alias in the loader's RAM hive. */
#include <stdint.h>

#define EXT __attribute__((section(".dxe_ext.text")))
#define EXT_RO __attribute__((section(".dxe_ext.rodata")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

typedef uint32_t (*get_memory_map_fn)(uint32_t *, void *, uint32_t *, uint32_t *, uint32_t *);

enum {
    PAGE_SIZE = 4096,
    ALIAS_PAGE = 0xB000,
    DRIVE_ALIAS = 0xFA4,
    VOLUME_ALIAS = 0xFC4,
    DMIO_WORDS = 2,
    ID_WORDS = 4,
};

static uint64_t memory_map[4096] EXT_RW = {0};
static uint32_t *patched_page EXT_RW = 0;
static const uint32_t data_id[ID_WORDS] EXT_RO = {0x0A0F6733, 0x415F1E38, 0x8B436BBB, 0x13F6BB79};
static const uint32_t op3_id[ID_WORDS] EXT_RO = {0x77771010, 0x44441111, 0x00008888, 0x01000000};
static const uint16_t hive_name[] EXT_RO = u"\\windows\\System32\\config\\SYSTEM";

static EXT uint32_t identity_access(uint32_t address, uint32_t write) {
    uint32_t sctlr, par;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    if ((sctlr & 1U) == 0U) {
        return 1U;
    }
    if (write) {
        __asm__ volatile("mcr p15, 0, %0, c7, c8, 1\n isb" :: "r"(address) : "memory");
    } else {
        __asm__ volatile("mcr p15, 0, %0, c7, c8, 0\n isb" :: "r"(address) : "memory");
    }
    __asm__ volatile("mrc p15, 0, %0, c7, c4, 0" : "=r"(par));
    return (par & 1U) == 0U && ((par ^ address) >> 12) == 0U;
}

static EXT uint32_t match_alias(const uint32_t *alias, const uint32_t *id) {
    if (alias[-1] != 0xFFFFFFE0U || alias[0] != 0x4F494D44U || alias[1] != 0x3A44493AU) {
        return 0U;
    }
    for (uint32_t i = 0; i < ID_WORDS; ++i) {
        if (alias[DMIO_WORDS+i] != id[i]) {
            return 0U;
        }
    }
    return 1U;
}

#ifndef OP3_WINDOWS_DATA_ALIAS_WIDE
static EXT uint32_t match_system_hive(const uint32_t *page) {
    if (page[0] != 0x66676572U || page[5] != 1U || page[6] != 5U || page[9] != 0x20U ||
        page[10] < 0xB000U || page[11] != 1U) {
        return 0U;
    }
    const uint16_t *name = (const uint16_t *)(page+12);
    for (uint32_t i = 0; i < sizeof(hive_name)/sizeof(hive_name[0]); ++i) {
        if (name[i] != hive_name[i]) {
            return 0U;
        }
    }
    return 1U;
}
#endif

static EXT void set_data_alias(uint32_t *page, const uint32_t *id) {
    uint32_t *drive = page+DRIVE_ALIAS/4U+DMIO_WORDS;
    uint32_t *volume = page+VOLUME_ALIAS/4U+DMIO_WORDS;
    for (uint32_t i = 0; i < ID_WORDS; ++i) {
        drive[i] = id[i];
        volume[i] = id[i];
    }
    __asm__ volatile(
        "mcr p15, 0, %0, c7, c10, 1\n mcr p15, 0, %1, c7, c10, 1\n dsb sy"
        :: "r"(drive), "r"(volume) : "memory");
}

EXT void op3_data_alias_restore(void) {
    if (patched_page) {
        set_data_alias(patched_page, data_id);
        patched_page = 0;
    }
}

EXT uint32_t op3_data_alias_prepare(const uint8_t *bs, uint32_t expected_key) {
    get_memory_map_fn get = *(get_memory_map_fn *)(bs+0x28U);
    uint32_t bytes = sizeof(memory_map), key = 0, stride = 0, version = 0;
    if (get(&bytes, memory_map, &key, &stride, &version) != 0U ||
        bytes > sizeof(memory_map) || stride < 40U || stride > bytes || (stride & 7U) != 0U) {
        return 1U;
    }
    if (key != expected_key) {
        return 2U;
    }

    uint32_t *candidate = 0;
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
    uint32_t saw_bin = 0;
    uint32_t already_set = 0;
#endif
    uint32_t budget = 0x40000U;
    for (uint32_t off = 0; off+stride <= bytes; off += stride) {
        const uint64_t *desc = (const uint64_t *)((const uint8_t *)memory_map+off);
        uint32_t type = (uint32_t)desc[0];
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
        if (type < 1U || type > 4U || desc[1] < 0x40000000ULL || desc[1] >= 0x100000000ULL) {
#else
        if (type != 2U || desc[1] < 0x40000000ULL || desc[1] >= 0x100000000ULL) {
#endif
            continue;
        }
        uint64_t limit = (0x100000000ULL-desc[1]) >> 12;
        uint32_t pages = (uint32_t)(desc[3] < limit ? desc[3] : limit);
        if (pages > budget) {
            return 3U;
        }
        budget -= pages;
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
        for (uint32_t index = 0; index < pages; ++index) {
            uint32_t address = (uint32_t)desc[1]+index*PAGE_SIZE;
            uint32_t *aliases = (uint32_t *)(uintptr_t)address;
            if (!identity_access(address, 0U) || aliases[0] != 0x6E696268U ||
                aliases[1] != 0xA000U || aliases[2] != PAGE_SIZE ||
                aliases[8] != 0xFFFFFE40U || aliases[9] != 0x00006B73U ||
                aliases[0xF88U/4U] != 0x746C754DU || aliases[0xF8CU/4U] != 0x656C7069U ||
                aliases[0xF90U/4U] != 0x65726F46U) {
                continue;
            }
            saw_bin = 1U;
            if (!identity_access(address, 1U)) {
                continue;
            }
#else
        for (uint32_t index = 0; index+ALIAS_PAGE/PAGE_SIZE < pages; ++index) {
            uint32_t base = (uint32_t)desc[1]+index*PAGE_SIZE;
            uint32_t address = base+ALIAS_PAGE;
            const uint32_t *header = (const uint32_t *)(uintptr_t)base;
            uint32_t *aliases = (uint32_t *)(uintptr_t)address;
            if (!identity_access(base, 0U) || !match_system_hive(header)) {
                continue;
            }
            if (!identity_access(address, 1U) || aliases[0] != 0x6E696268U ||
                aliases[1] != 0xA000U || aliases[2] != PAGE_SIZE) {
                continue;
            }
#endif
            if (!match_alias(aliases+DRIVE_ALIAS/4U, data_id) ||
                !match_alias(aliases+VOLUME_ALIAS/4U, data_id)) {
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
                if (!match_alias(aliases+DRIVE_ALIAS/4U, op3_id) ||
                    !match_alias(aliases+VOLUME_ALIAS/4U, op3_id)) {
                    continue;
                }
                already_set = 1U;
#else
                continue;
#endif
            }
            if (candidate && candidate != aliases) {
                return 4U;
            }
            candidate = aliases;
        }
    }
    if (!candidate) {
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
        return saw_bin ? 6U : 5U;
#else
        return 5U;
#endif
    }
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
    if (!already_set) {
#endif
    set_data_alias(candidate, op3_id);
    patched_page = candidate;
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
    }
#endif
    return (uint32_t)(uintptr_t)candidate;
}
