/* Development-only: show Windows bug checks on the panel.
 * Retail W10M 14393.953 ntoskrnl.exe (SHA-256 807bbb22...). At ExitBootServices,
 * with the image located by op3_ci_dev, branch KeBugCheck2 to op3_bc_stub in the
 * zero tail of .text and give the reserved guard the mailbox's physical address.
 */
#include <stdint.h>
#include "op3_thumb_branch.h"

#define EXT    __attribute__((section(".dxe_ext.text")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

enum {
    BC_SITE_RVA  = 0x122E34U,  /* KeBugCheck2: push.w {r4-r11,lr} ... */
#ifdef OP3_BC_TREE_TRACE
    BC_CAVE_RVA  = 0x1CBE40U,  /* .text VirtualSize ends at 0x1CBE34 */
#else
    BC_CAVE_RVA  = 0x1CBF00U,
#endif
    BC_CAVE_SIZE = 0x1CC000U - BC_CAVE_RVA,
    BC_MBOX_RVA  = 0x21C100U,  /* .data VirtualSize ends at 0x21C06C; page ends at 0x21D000 */
    BC_MBOX_SIZE = 0x1C0U,
};

extern const uint8_t op3_bc_stub[];
extern const uint8_t op3_bc_stub_anchor[];
extern const uint8_t op3_bc_stub_lit[];
extern const uint8_t op3_bc_stub_end[];
extern const uint8_t op3_reset_guard_secondary[];
extern const uint8_t op3_bc_mbox_pa[];
extern const uint8_t op3_bc_ranges[];

enum { BC_MAX_RANGES = 96U };  /* must match OP3_BC_MAX_RANGES in op3_reset_guard.S */
typedef uint32_t (*get_memory_map_fn)(uint32_t *, void *, uint32_t *, uint32_t *, uint32_t *);
static uint64_t bc_map[2048] EXT_RW = {0};

static uint32_t *bc_site EXT_RW = 0;
static uint32_t bc_site_word EXT_RW = 0;
static uint8_t *bc_cave EXT_RW = 0;
static uint32_t bc_cave_len EXT_RW = 0;

#ifdef OP3_BC_WAIT_DIAG
enum { BC_WAIT_RVA = 0x5D228U };
extern const uint8_t op3_bc_wait_stub[], op3_bc_wait_anchor[], op3_bc_wait_lit[];
extern const uint8_t op3_bc_wait_resume[], op3_bc_wait_end[];
static uint32_t *bc_wait_site EXT_RW = 0;
static uint32_t bc_wait_word EXT_RW = 0;
#endif

static EXT uint32_t bc_access(uint32_t address, uint32_t write) {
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

static EXT void bc_sync(uint32_t start, uint32_t bytes) {
    for (uint32_t a = start & ~63U; a < start + bytes; a += 64U) {
        __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(a) : "memory");
    }
    uint32_t zero = 0U;
    __asm__ volatile("dsb sy\n mcr p15, 0, %0, c7, c5, 0\n mcr p15, 0, %0, c7, c5, 6\n dsb sy\n isb"
                     :: "r"(zero) : "memory");
}

EXT void op3_bc_restore(void) {
#ifdef OP3_BC_WAIT_DIAG
    if (bc_wait_site) {
        *bc_wait_site = bc_wait_word;
        bc_sync((uint32_t)(uintptr_t)bc_wait_site, 4U);
        bc_wait_site = 0;
    }
#endif
    if (bc_site) {
        *bc_site = bc_site_word;
        bc_sync((uint32_t)(uintptr_t)bc_site, 4U);
        bc_site = 0;
    }
    if (bc_cave) {
        for (uint32_t i = 0; i < bc_cave_len; ++i) {
            bc_cave[i] = 0U;
        }
        bc_sync((uint32_t)(uintptr_t)bc_cave, bc_cave_len);
        bc_cave = 0;
    }
}

/* nt: physical (identity-mapped) base of ntoskrnl. guard: reserved guard page.
 * Returns 0 when armed. */
/* RAM the guard may scan once Windows has moved ntoskrnl: UEFI loader, boot
 * services and conventional memory below 4 GiB, merged. */
static EXT uint32_t bc_fill_ranges(const uint8_t *bs, uint32_t *out) {
    get_memory_map_fn get = *(get_memory_map_fn *)(bs + 0x28U);
    uint32_t bytes = sizeof(bc_map), key = 0, stride = 0, version = 0;
    if (get(&bytes, bc_map, &key, &stride, &version) != 0U || stride < 40U || stride > bytes) {
        return 0U;
    }
    uint32_t n = 0;
    for (uint32_t pos = 0; pos + stride <= bytes; pos += stride) {
        const uint64_t *d = (const uint64_t *)((const uint8_t *)bc_map + pos);
        uint32_t type = (uint32_t)d[0];
        if (!((type >= 1U && type <= 4U) || type == 7U) || d[1] < 0x40000000ULL || d[1] >= 0x100000000ULL) {
            continue;
        }
        uint64_t end = d[1] + (d[3] << 12);
        if (end > 0xFFFFF000ULL) {
            end = 0xFFFFF000ULL;
        }
        uint32_t a = (uint32_t)d[1], b = (uint32_t)end;
        uint32_t merged = 0;
        for (uint32_t i = 0; i < n; ++i) {
            if (out[2U * i + 1U] == a) { out[2U * i + 1U] = b; merged = 1; break; }
            if (out[2U * i] == b) { out[2U * i] = a; merged = 1; break; }
        }
        if (!merged) {
            if (n == BC_MAX_RANGES) {
                return 0U;
            }
            out[2U * n] = a;
            out[2U * n + 1U] = b;
            ++n;
        }
    }
    return n;
}

EXT uint32_t op3_bc_prepare(uint32_t nt, uint8_t *guard, const uint8_t *bs) {
    if (nt < 0x40000000U || !guard) {
        return 1U;
    }
    const uint8_t *stub_end = op3_bc_stub_end;
#ifdef OP3_BC_WAIT_DIAG
    stub_end = op3_bc_wait_end;
    uint32_t wait_site = nt + BC_WAIT_RVA;
    if (!bc_access(wait_site, 1U) || *(const uint32_t *)(uintptr_t)wait_site != 0x4293680BU) {
        return 6U;
    }
#endif
    uint32_t len = (uint32_t)(stub_end - op3_bc_stub);
    uint32_t site = nt + BC_SITE_RVA, cave = nt + BC_CAVE_RVA, mbox = nt + BC_MBOX_RVA;
    if (len == 0U || len > BC_CAVE_SIZE || (len & 3U) ||
        !bc_access(site, 1U) || !bc_access(cave, 1U) || !bc_access(mbox, 1U)) {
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
    bc_sync(mbox, BC_MBOX_SIZE);
    for (uint32_t i = 0; i < len; ++i) {
        c[i] = op3_bc_stub[i];
    }
    uint32_t anchor = cave + (uint32_t)(op3_bc_stub_anchor - op3_bc_stub);
    *(uint32_t *)(c + (op3_bc_stub_lit - op3_bc_stub)) = mbox - (anchor + 4U);
#ifdef OP3_BC_WAIT_DIAG
    uint32_t wait_anchor = cave + (uint32_t)(op3_bc_wait_anchor - op3_bc_stub);
    uint32_t wait_resume = cave + (uint32_t)(op3_bc_wait_resume - op3_bc_stub);
    *(uint32_t *)(c + (op3_bc_wait_lit - op3_bc_stub)) = mbox - (wait_anchor + 4U);
    *(uint32_t *)(uintptr_t)wait_resume = op3_thumb_bw(wait_resume, wait_site + 4U);
#endif
    bc_cave = c;
    bc_cave_len = len;
    bc_sync(cave, len);
    bc_site_word = w[0];
    bc_site = (uint32_t *)(uintptr_t)site;
    *bc_site = op3_thumb_bw(site, cave);
    bc_sync(site, 4U);
#ifdef OP3_BC_WAIT_DIAG
    bc_wait_site = (uint32_t *)(uintptr_t)wait_site;
    bc_wait_word = *bc_wait_site;
    *bc_wait_site = op3_thumb_bw(wait_site, cave + (uint32_t)(op3_bc_wait_stub - op3_bc_stub));
    bc_sync(wait_site, 4U);
#endif
    uint32_t *ranges = (uint32_t *)(guard + (op3_bc_ranges - op3_reset_guard_secondary));
    ranges[0] = bc_fill_ranges(bs, ranges + 1);
    bc_sync((uint32_t)(uintptr_t)ranges, 4U + 8U * BC_MAX_RANGES);
    uint32_t *slot = (uint32_t *)(guard + (op3_bc_mbox_pa - op3_reset_guard_secondary));
    *slot = mbox;
    bc_sync((uint32_t)(uintptr_t)slot, 4U);
    return ranges[0] ? 0U : 5U;
}
