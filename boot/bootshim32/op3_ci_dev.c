/* Development-only boot hook: pass g_CiOptions = 0 to CiInitialize in retail
 * W10M 14393.953 ntoskrnl.exe so custom OP3 hardware drivers (op3touch.sys)
 * can load on an unlocked OnePlus 3 while keeping SecureBootPolicy.p7b intact
 * for bootarm.efi.
 */
#include <stdint.h>

#define EXT    __attribute__((section(".dxe_ext.text")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

typedef uint32_t (*get_memory_map_fn)(uint32_t *, void *, uint32_t *, uint32_t *, uint32_t *);

enum {
    PAGE_SIZE        = 4096U,
    CI_SITE_RVA      = 0x405C14U, /* SepInitializeCodeIntegrity: mov r2,r6 ; mov r0,r5 ; bl CiInitialize */
    CI_WORD0_ORIG    = 0x46284632U,
    CI_WORD0_PATCHED = 0x20004632U, /* mov r2, r6 ; movs r0, #0 */
    CI_WORD1_BL      = 0xFED8F4C8U,
    CI_WORD2_POP     = 0x8878E8BDU,
};

static uint64_t ci_map_buf[4096] EXT_RW = {0};
static uint32_t *ci_patched_word EXT_RW = 0;

static EXT uint32_t ci_identity_access(uint32_t address, uint32_t write) {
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

static EXT uint32_t ci_mapped_loader_page(uint32_t address, uint32_t bytes, uint32_t stride) {
    for (uint32_t pos = 0; pos + stride <= bytes; pos += stride) {
        const uint64_t *desc = (const uint64_t *)((const uint8_t *)ci_map_buf + pos);
        uint32_t type = (uint32_t)desc[0];
        if (type >= 1U && type <= 4U && address >= desc[1] &&
            ((address - desc[1]) >> 12) < desc[3]) {
            return 1U;
        }
    }
    return 0U;
}

static EXT uint32_t ci_match_ntoskrnl(const uint32_t *p) {
    if ((p[0] & 0xFFFFU) != 0x5A4DU || p[0x3CU / 4U] != 0xF8U ||
        p[0xF8U / 4U] != 0x4550U || p[0xFCU / 4U] != 0x001801C4U ||
        p[0x100U / 4U] != 0x58BA5872U || p[0x148U / 4U] != 0x580000U) {
        return 0U;
    }
    const uint32_t *s = p + 0x3A8U / 4U; /* PAGE section header */
    return s[0] == 0x45474150U && s[1] == 0U && s[2] == 0x21722EU &&
           s[3] == 0x26F000U && s[4] == 0x218000U && s[9] == 0x60000020U;
}

static EXT void ci_write_sync(uint32_t *ptr, uint32_t val) {
    *ptr = val;
    uint32_t line = (uint32_t)(uintptr_t)ptr & ~63U;
    uint32_t zero = 0U;
    __asm__ volatile(
        "mcr p15, 0, %0, c7, c10, 1\n"
        "dsb sy\n"
        "mcr p15, 0, %1, c7, c5, 0\n"
        "mcr p15, 0, %1, c7, c5, 6\n"
        "dsb sy\n"
        "isb"
        :: "r"(line), "r"(zero) : "memory");
}

EXT void op3_ci_dev_restore(void) {
    if (ci_patched_word) {
        ci_write_sync(ci_patched_word, CI_WORD0_ORIG);
        ci_patched_word = 0;
    }
}

EXT uint32_t op3_ci_dev_prepare(const uint8_t *bs, uint32_t expected_key) {
    get_memory_map_fn get = *(get_memory_map_fn *)(bs + 0x28U);
    uint32_t bytes = sizeof(ci_map_buf), key = 0, stride = 0, version = 0;
    if (get(&bytes, ci_map_buf, &key, &stride, &version) != 0U ||
        bytes > sizeof(ci_map_buf) || stride < 40U || stride > bytes ||
        (stride & 7U) != 0U) {
        return 1U;
    }
    if (key != expected_key) {
        return 2U;
    }

    uint32_t *found = 0;
    uint32_t budget = 0x40000U;
    for (uint32_t pos = 0; pos + stride <= bytes; pos += stride) {
        const uint64_t *desc = (const uint64_t *)((const uint8_t *)ci_map_buf + pos);
        uint32_t type = (uint32_t)desc[0];
        if (type < 1U || type > 4U || desc[1] < 0x40000000ULL || desc[1] >= 0x100000000ULL) {
            continue;
        }
        uint64_t limit = (0x100000000ULL - desc[1]) >> 12;
        uint32_t pages = (uint32_t)(desc[3] < limit ? desc[3] : limit);
        if (pages > budget) {
            return 3U;
        }
        budget -= pages;
        uint32_t page = (uint32_t)desc[1];
        for (uint32_t i = 0; i < pages; ++i, page += PAGE_SIZE) {
            if (page > 0xFFFFFFFFU - CI_SITE_RVA || !ci_identity_access(page, 0U) ||
                !ci_match_ntoskrnl((const uint32_t *)(uintptr_t)page)) {
                continue;
            }
            uint32_t site = page + CI_SITE_RVA;
            if (!ci_mapped_loader_page(site, bytes, stride) || !ci_identity_access(site, 1U)) {
                continue;
            }
            uint32_t *w = (uint32_t *)(uintptr_t)site;
            if (w[0] == CI_WORD0_ORIG && w[1] == CI_WORD1_BL && w[2] == CI_WORD2_POP) {
                if (found && found != w) {
                    return 4U;
                }
                found = w;
            }
        }
    }
    if (!found) {
        return 5U;
    }
    ci_write_sync(found, CI_WORD0_PATCHED);
    ci_patched_word = found;
    return (uint32_t)(uintptr_t)found;
}
