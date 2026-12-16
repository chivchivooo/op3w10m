/* Development-only: patch boot-start driver images that winload has already
 * loaded and verified, at ExitBootServices (before Windows maps them).
 * Used for PEP bisects and QcTree initialization diagnostics on OnePlus 3.
 * Each patch checks the original word first.
 */
#include <stdint.h>
#include "op3_qctree_trace.h"
#include "op3_thumb_branch.h"

#define EXT    __attribute__((section(".dxe_ext.text")))
#define EXT_RO __attribute__((section(".dxe_ext.rodata")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

typedef uint32_t (*get_memory_map_fn)(uint32_t *, void *, uint32_t *, uint32_t *, uint32_t *);

struct dp_image { uint32_t pe_offset, timestamp, size_of_image; };
struct dp_patch { uint32_t image, rva, old_word, new_word; };

#ifndef OP3_DRVPATCH_SET
#define OP3_DRVPATCH_SET 1
#endif

static const struct dp_image dp_images[] EXT_RO = {
#if OP3_DRVPATCH_SET == 3
    { 0x100U, 0x5892E58BU, 0x18000U },  /* QcTree8996.sys, c7314d0a... */
#else
    { 0x110U, 0x5892DE40U, 0x179000U }, /* qcpep8996.sys */
#endif
};

static const struct dp_patch dp_patches[] EXT_RO = {
#if OP3_DRVPATCH_SET == 1
    /* 0x87610 queues the CPR init work item (0x87308): return 0 at once. */
    { 0, 0x87610U, 0x48F0E92DU, 0x47702000U },
#elif OP3_DRVPATCH_SET == 2
    /* 0x87610 skipped and 0x13B23E..0x13B254 (four init calls) kept. */
    { 0, 0x87610U, 0x48F0E92DU, 0x47702000U },
#elif OP3_DRVPATCH_SET == 3
    { 0, OP3_TREE_INIT_FAILURE, 0x23009301U, 0 },
    { 0, OP3_TREE_CONNECT_FAILURE, 0x93009402U, 0 },
#endif
};

enum { DP_COUNT = sizeof(dp_patches) / sizeof(dp_patches[0]) };

static uint64_t dp_map[2048] EXT_RW = {0};
static uint32_t *dp_done_at[DP_COUNT] EXT_RW = {0};
static uint32_t dp_done_old[DP_COUNT] EXT_RW = {0};

#if OP3_DRVPATCH_SET == 3
extern const uint32_t op3_tree_trace_start[], op3_tree_trace_end[];
extern const uint32_t op3_tree_trace_init_return[], op3_tree_trace_connect[];
extern const uint32_t op3_tree_trace_connect_return[];
static uint32_t *dp_tree_code EXT_RW = 0;
#endif

static EXT uint32_t dp_access(uint32_t address, uint32_t write) {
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

static EXT void dp_write(uint32_t *p, uint32_t v) {
    *p = v;
    uint32_t zero = 0U;
    __asm__ volatile("mcr p15, 0, %0, c7, c14, 1\n dsb sy\n"
                     "mcr p15, 0, %1, c7, c5, 0\n mcr p15, 0, %1, c7, c5, 6\n dsb sy\n isb"
                     :: "r"((uint32_t)(uintptr_t)p & ~63U), "r"(zero) : "memory");
}

uint32_t op3_drvpatch_candidates EXT_RW = 0;

static EXT int32_t dp_match(const uint32_t *p) {
    if ((p[0] & 0xFFFFU) != 0x5A4DU) {
        return -1;
    }
    uint32_t lfa = p[0x3CU / 4U];
    if (lfa < 0x40U || lfa > 0x400U || (lfa & 3U) || p[lfa / 4U] != 0x4550U || (p[lfa / 4U + 1U] & 0xFFFFU) != 0x01C4U) {
        return -1;
    }
    ++op3_drvpatch_candidates;
    for (uint32_t i = 0; i < sizeof(dp_images) / sizeof(dp_images[0]); ++i) {
        if (lfa == dp_images[i].pe_offset && p[(lfa + 8U) / 4U] == dp_images[i].timestamp &&
            p[(lfa + 24U + 56U) / 4U] == dp_images[i].size_of_image) {
            return (int32_t)i;
        }
    }
    return -1;
}

EXT void op3_drvpatch_restore(void) {
    for (uint32_t i = 0; i < DP_COUNT; ++i) {
        if (dp_done_at[i]) {
            dp_write(dp_done_at[i], dp_done_old[i]);
            dp_done_at[i] = 0;
        }
    }
#if OP3_DRVPATCH_SET == 3
    if (dp_tree_code) {
        for (uint32_t i = 0; i < (uint32_t)(op3_tree_trace_end - op3_tree_trace_start); ++i) {
            dp_write(dp_tree_code + i, 0U);
        }
        dp_tree_code = 0;
    }
#endif
}

#if OP3_DRVPATCH_SET == 3
static EXT uint32_t dp_tree_install(uint32_t image) {
    uint32_t code = image + OP3_TREE_TRACE_CODE;
    uint32_t record = image + OP3_TREE_TRACE_RECORD;
    uint32_t *dst = (uint32_t *)(uintptr_t)code;
    uint32_t words = (uint32_t)(op3_tree_trace_end - op3_tree_trace_start);
    if (!words || words > 64U || !dp_access(code, 1U) || !dp_access(record, 1U)) {
        return 0;
    }
    for (uint32_t i = 0; i < DP_COUNT; ++i) {
        uint32_t site = image + dp_patches[i].rva;
        if (!dp_access(site, 1U) || *(const uint32_t *)(uintptr_t)site != dp_patches[i].old_word) {
            return 0;
        }
    }
    const uint32_t *data = (const uint32_t *)(uintptr_t)record;
    if (data[0] || data[1] || data[2] || data[3]) {
        return 0;
    }
    for (uint32_t i = 0; i < words; ++i) {
        if (dst[i]) {
            return 0;
        }
    }
    for (uint32_t i = 0; i < words; ++i) {
        dp_write(dst + i, op3_tree_trace_start[i]);
    }
    dp_tree_code = dst;
    uint32_t *init_return = dst + (op3_tree_trace_init_return - op3_tree_trace_start);
    uint32_t *connect_return = dst + (op3_tree_trace_connect_return - op3_tree_trace_start);
    dp_write(init_return, op3_thumb_bw((uint32_t)(uintptr_t)init_return, image + OP3_TREE_INIT_FAILURE + 4U));
    dp_write(connect_return, op3_thumb_bw((uint32_t)(uintptr_t)connect_return, image + OP3_TREE_CONNECT_FAILURE + 4U));
    uint32_t connect = (uint32_t)(uintptr_t)(dst + (op3_tree_trace_connect - op3_tree_trace_start));
    for (uint32_t i = 0; i < DP_COUNT; ++i) {
        uint32_t site = image + dp_patches[i].rva;
        dp_done_at[i] = (uint32_t *)(uintptr_t)site;
        dp_done_old[i] = dp_patches[i].old_word;
        dp_write(dp_done_at[i], op3_thumb_bw(site, i == 0 ? code : connect));
    }
    return DP_COUNT;
}
#endif

/* Returns the number of patches applied. */
EXT uint32_t op3_drvpatch_apply(const uint8_t *bs) {
    get_memory_map_fn get = *(get_memory_map_fn *)(bs + 0x28U);
    uint32_t bytes = sizeof(dp_map), key = 0, stride = 0, version = 0;
    if (get(&bytes, dp_map, &key, &stride, &version) != 0U || stride < 40U || stride > bytes) {
        return 0U;
    }
    uint32_t applied = 0;
    for (uint32_t pos = 0; pos + stride <= bytes; pos += stride) {
        const uint64_t *d = (const uint64_t *)((const uint8_t *)dp_map + pos);
        uint32_t type = (uint32_t)d[0];
        if (type < 1U || type > 4U || d[1] < 0x40000000ULL || d[1] >= 0x100000000ULL) {
            continue;
        }
        uint64_t limit = (0x100000000ULL - d[1]) >> 12;
        uint32_t pages = (uint32_t)(d[3] < limit ? d[3] : limit);
        uint32_t page = (uint32_t)d[1];
        for (uint32_t k = 0; k < pages; ++k, page += 0x1000U) {
            if (!dp_access(page, 0U)) {
                continue;
            }
            int32_t img = dp_match((const uint32_t *)(uintptr_t)page);
            if (img < 0) {
                continue;
            }
#if OP3_DRVPATCH_SET == 3
            applied = dp_tree_install(page);
            if (applied) {
                return applied;
            }
#else
            for (uint32_t i = 0; i < DP_COUNT; ++i) {
                if (dp_patches[i].image != (uint32_t)img || dp_done_at[i]) {
                    continue;
                }
                uint32_t a = page + dp_patches[i].rva;
                if (!dp_access(a, 1U)) {
                    continue;
                }
                uint32_t *w = (uint32_t *)(uintptr_t)a;
                if (*w != dp_patches[i].old_word) {
                    continue;
                }
                dp_done_old[i] = *w;
                dp_write(w, dp_patches[i].new_word);
                dp_done_at[i] = w;
                ++applied;
            }
#endif
        }
    }
    return applied;
}
