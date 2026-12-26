#include <stdint.h>
#include "op3_thumb_branch.h"

#define EXT    __attribute__((section(".dxe_ext.text")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

enum {
    BC_SITE_RVA      = 0x122E34U,
    /* INITKDBG section (VA 0x1CC000..0x1DD000, ch=0x68000020: CODE|R|X|NOT_PAGED,
     * non-discardable, identical flags to .text, skipped by PatchGuard) has
     * 0x6D8 B of unused trailing zero padding at 0x1DC928..0x1DD000.
     * Align cave to 64 B at 0x1DC940 -> 0x6C0 (1728 B) contiguous RX cave. */
    BC_CAVE_RVA      = 0x1DC940U,
    BC_CAVE_SIZE     = 0x1DD000U - BC_CAVE_RVA,
    BC_MBOX_RVA      = 0x21C100U,
    BC_MBOX_SIZE     = 0x100U,
    SPMI_CORE_PHYS   = 0x0400F000U,
    SPMI_CHNLS_PHYS  = 0x04400000U,
    SPMI_APID_STRIDE = 0x00008000U,
    SPMI_REG_CHNL0   = 0x00000800U,
    SPMI_MAX_APIDS   = 512U,
    SPMI_VER_V2_MIN  = 0x20010000U,
    PM8994_PON_PPID  = 0x0008U,
};

extern const uint8_t op3_bc_ramoops_stub[];
extern const uint8_t op3_bc_ramoops_anchor[];
extern const uint8_t op3_bc_ramoops_lit[];
extern const uint8_t op3_bc_pon_phys[];
extern const uint8_t op3_bc_ramoops_end[];

static uint32_t *bcr_site EXT_RW = 0;
static uint32_t bcr_site_word EXT_RW = 0;
static uint8_t *bcr_cave EXT_RW = 0;
static uint32_t bcr_cave_len EXT_RW = 0;

static EXT uint32_t bcr_access(uint32_t address, uint32_t write) {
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

static EXT void bcr_sync(uint32_t start, uint32_t bytes) {
    for (uint32_t a = start & ~63U; a < start + bytes; a += 64U) {
        __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(a) : "memory");
    }
    uint32_t zero = 0U;
    __asm__ volatile("dsb sy\n mcr p15, 0, %0, c7, c5, 0\n mcr p15, 0, %0, c7, c5, 6\n dsb sy\n isb"
                     :: "r"(zero) : "memory");
}

static EXT uint32_t bcr_find_pon_chnl(void) {
    if (!bcr_access(SPMI_CORE_PHYS, 0U) ||
        !bcr_access(SPMI_CORE_PHYS + SPMI_REG_CHNL0, 0U)) {
        return 0U;
    }
    const volatile uint32_t *core = (const volatile uint32_t *)(uintptr_t)SPMI_CORE_PHYS;
    if (core[0] < SPMI_VER_V2_MIN) {
        return 0U;
    }
    const volatile uint32_t *chnl = (const volatile uint32_t *)(uintptr_t)(SPMI_CORE_PHYS + SPMI_REG_CHNL0);
    for (uint32_t apid = 0U; apid < SPMI_MAX_APIDS; ++apid) {
        if (((chnl[apid] >> 8) & 0xFFFU) == PM8994_PON_PPID) {
            return SPMI_CHNLS_PHYS + apid * SPMI_APID_STRIDE;
        }
    }
    return 0U;
}

EXT void op3_bc_ramoops_restore(void) {
    if (bcr_site) {
        *bcr_site = bcr_site_word;
        bcr_sync((uint32_t)(uintptr_t)bcr_site, 4U);
        bcr_site = 0;
    }
    if (bcr_cave) {
        for (uint32_t i = 0; i < bcr_cave_len; ++i) {
            bcr_cave[i] = 0U;
        }
        bcr_sync((uint32_t)(uintptr_t)bcr_cave, bcr_cave_len);
        bcr_cave = 0;
    }
}

EXT uint32_t op3_bc_ramoops_prepare(uint32_t nt) {
    if (nt < 0x40000000U) {
        return 1U;
    }
    uint32_t len = (uint32_t)(op3_bc_ramoops_end - op3_bc_ramoops_stub);
    uint32_t site = nt + BC_SITE_RVA, cave = nt + BC_CAVE_RVA, mbox = nt + BC_MBOX_RVA;
    if (len == 0U || len > BC_CAVE_SIZE || (len & 3U) ||
        !bcr_access(site, 1U) || !bcr_access(cave, 1U) || !bcr_access(mbox, 1U)) {
        return 2U;
    }
    const uint32_t *w = (const uint32_t *)(uintptr_t)site;
    if (w[0] != 0x4FF0E92DU || w[1] != 0x0B1CF10DU || w[2] != 0x7D2BF5ADU || w[3] != 0x9BB54698U) {
        return 3U;
    }
    uint8_t *c = (uint8_t *)(uintptr_t)cave;
    for (uint32_t i = 0; i < len; ++i) {
        if (c[i] != 0U) {
            return 4U;
        }
    }
    uint32_t *m = (uint32_t *)(uintptr_t)mbox;
    for (uint32_t i = 0; i < BC_MBOX_SIZE / 4U; ++i) {
        m[i] = 0U;
    }
    bcr_sync(mbox, BC_MBOX_SIZE);
    for (uint32_t i = 0; i < len; ++i) {
        c[i] = op3_bc_ramoops_stub[i];
    }
    uint32_t anchor = cave + (uint32_t)(op3_bc_ramoops_anchor - op3_bc_ramoops_stub);
    *(uint32_t *)(c + (op3_bc_ramoops_lit - op3_bc_ramoops_stub)) = mbox - (anchor + 4U);
    *(uint32_t *)(c + (op3_bc_pon_phys - op3_bc_ramoops_stub)) = bcr_find_pon_chnl();
    bcr_cave = c;
    bcr_cave_len = len;
    bcr_sync(cave, len);
    bcr_site_word = w[0];
    bcr_site = (uint32_t *)(uintptr_t)site;
    *bcr_site = op3_thumb_bw(site, cave);
    bcr_sync(site, 4U);
    return 0U;
}
