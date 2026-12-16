/* One-shot probes for the ARM32 Windows images used by this port. */
#include <stdint.h>

#define EXT __attribute__((section(".dxe_ext.text")))
#define EXT_RO __attribute__((section(".dxe_ext.rodata")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

#if defined(OP3_KERNEL_SECOND_INIT_RETURN) || defined(OP3_KERNEL_DEBUG_RETURN) || defined(OP3_KERNEL_SECOND_INIT_CALL)
#define OP3_KERNEL_HALFWORD_MARKER
#endif
#if defined(OP3_KERNEL_RESUME) || defined(OP3_KERNEL_BUGCHECK) || defined(OP3_KERNEL_IDLE) || defined(OP3_KERNEL_PHASE1) || (defined(OP3_UFS_SITE) && !defined(OP3_UFS_INLINE))
#define OP3_KERNEL_PADDING
#endif

enum {
    MEMORY_MAP_FAILED = 1U,
    MEMORY_MAP_CHANGED = 2U,
    KERNEL_NOT_FOUND = 3U,
    KERNEL_AMBIGUOUS = 4U,
    SCAN_LIMIT = 5U,
    INVALID_STUB = 6U,
#ifdef OP3_KERNEL_SECOND_INIT_RETURN
    PATCH_OFFSET = 0xB4U,
#elif defined(OP3_KERNEL_SECOND_INIT_CALL)
    PATCH_OFFSET = 0xB0U,
#elif defined(OP3_KERNEL_DEBUG_RETURN)
    PATCH_OFFSET = 0x74U,
#elif defined(OP3_KERNEL_INIT_RETURN)
    PATCH_OFFSET = 0x64U,
#elif defined(OP3_KERNEL_POST_ENTRY)
    PATCH_OFFSET = 4U,
#endif
#ifdef OP3_KERNEL_PADDING
    PADDING_UNAVAILABLE = 7U,
#endif
    IMAGE_ENTRY_RVA =
#ifdef OP3_KERNEL_UFS
        0x7000U,
#else
        0x25F000U,
#endif
    PAGE_BYTES = 4096U,
};

typedef uint32_t (*get_memory_map_fn)(uint32_t *, void *, uint32_t *, uint32_t *, uint32_t *);

static const uint32_t image_entry_signature[] EXT_RO = {
#ifdef OP3_KERNEL_UFS
    // MAINOS storufs.sys SHA-256 e2fbffe45d9e5e068cbbd561d0b220641a048665df7adb0e6180c8d01d6e8a50
    0x4830E92DU, 0x0B08F10DU, 0x460CB0A0U, 0xF0004605U,
    0x4668F843U, 0x21002280U, 0xFA24F7FAU, 0x93002380U,
#else
    // MAINOS ntoskrnl.exe SHA-256 807bbb2253cdd292b077b4f65f554a174f1894f986b13039fb6631661e470f81
    0x6008493CU, 0xF04F4604U, 0x6CE50B00U, 0x2D00483AU,
    0x4605BF08U, 0x60B0F5A5U, 0x0F90EE0DU, 0x60C06105U,
#endif
};

static uint64_t map_buffer[4096] EXT_RW = {0};
static uint32_t *armed_entry EXT_RW = 0;
#ifdef OP3_KERNEL_LPB_DATA_ALIAS
enum { LPB_CAVE_DELTA = 0xF600U };
static uint32_t *armed_loader_entry EXT_RW = 0;
extern const uint32_t op3_lpb_alias_stub[];
extern const uint32_t op3_lpb_alias_stub_end[];
extern const uint32_t op3_lpb_alias_resume[];
extern const uint32_t op3_lpb_alias_mpidr[];
#endif
#ifdef OP3_KERNEL_PADDING
static uint32_t saved_entry_word EXT_RW = 0;
#else
static uint32_t saved_entry[128] EXT_RW = {0};
static uint32_t armed_words EXT_RW = 0;
#endif
#ifdef OP3_KERNEL_HALFWORD_MARKER
static uint16_t saved_marker_halfword EXT_RW = 0;
#endif

extern const uint32_t op3_nt_entry_stub[];
extern const uint32_t op3_nt_entry_stub_end[];

#ifdef OP3_KERNEL_SMSS_FILE
extern const uint32_t op3_nt_resume_create_file[];
#endif
#ifdef OP3_NT_WININIT_RETURN
extern const uint32_t op3_nt_wininit_native[];
#endif
#ifdef OP3_KERNEL_RESUME
extern const uint32_t op3_nt_resume_original_word[];
extern const uint32_t op3_nt_resume_entry_branch[];
extern const uint32_t op3_nt_resume_next_branch[];
#endif

#ifdef OP3_KERNEL_PADDING
static EXT uint32_t stub_offset(const uint32_t *symbol) {
    return (uint32_t)((uintptr_t)symbol-(uintptr_t)op3_nt_entry_stub);
}

static EXT uint32_t thumb_branch(uint32_t from, uint32_t to) {
    uint32_t disp = to-(from+4U);
    uint32_t sign = (disp >> 24) & 1U;
    uint32_t j1 = 1U ^ sign ^ ((disp >> 23) & 1U);
    uint32_t j2 = 1U ^ sign ^ ((disp >> 22) & 1U);
    uint32_t first = 0xF000U | (sign << 10) | ((disp >> 12) & 0x3FFU);
    uint32_t second = 0x9000U | (j1 << 13) | (j2 << 11) | ((disp >> 1) & 0x7FFU);
    return first | (second << 16);
}
#endif

#if defined(OP3_KERNEL_PADDING) || defined(OP3_UFS_INLINE)
static EXT uint32_t read_patch_word(const uint32_t *p) {
#ifdef OP3_UFS_SITE
    const uint16_t *half = (const uint16_t *)p;
    return half[0] | ((uint32_t)half[1] << 16);
#else
    return *p;
#endif
}
#endif

#ifdef OP3_KERNEL_PADDING
static EXT void write_patch_word(uint32_t *p, uint32_t value) {
#ifdef OP3_UFS_SITE
    uint16_t *half = (uint16_t *)p;
    half[0] = (uint16_t)value;
    half[1] = (uint16_t)(value >> 16);
#else
    *p = value;
#endif
}
#endif

static EXT uint32_t identity_access(uint32_t address, uint32_t write) {
    uint32_t sctlr, par;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    if ((sctlr & 1U) == 0U) {
        return 1;
    }
    if (write) {
        __asm__ volatile("mcr p15, 0, %0, c7, c8, 1\n isb" :: "r"(address) : "memory");
    } else {
        __asm__ volatile("mcr p15, 0, %0, c7, c8, 0\n isb" :: "r"(address) : "memory");
    }
    __asm__ volatile("mrc p15, 0, %0, c7, c4, 0" : "=r"(par));
    return (par & 1U) == 0U && ((par ^ address) >> 12) == 0U;
}

static EXT uint32_t matching_header(const uint32_t *p) {
#ifdef OP3_KERNEL_UFS
#ifdef OP3_UFS_SITE
    const uint32_t *s = p+0x1E0U/4U;
    if (s[0] != 0x7865742EU || s[1] != 0x74U || s[2] != 0x2E1DU ||
        s[3] != 0x1000U || s[4] != 0x3000U || s[9] != 0x68000020U) {
        return 0;
    }
#endif
    return (p[0] & 0xFFFFU) == 0x5A4DU && p[0x3CU/4U] == 0xE8U &&
           p[0xE8U/4U] == 0x4550U && p[0xECU/4U] == 0x000701C4U &&
           p[0xF0U/4U] == 0x58BA58B7U && p[0x110U/4U] == (IMAGE_ENTRY_RVA|1U) &&
           p[0x138U/4U] == 0xA000U;
#else
#if defined(OP3_KERNEL_LPB_DATA_ALIAS)
    const uint32_t *locked = p+0x380U/4U;
    if (locked[0] != 0x45474150U || locked[1] != 0x00004B4CU || locked[2] != 0xF5A4U ||
        locked[3] != IMAGE_ENTRY_RVA || locked[4] != 0x10000U || locked[9] != 0x60000020U) {
        return 0;
    }
#endif
#ifdef OP3_KERNEL_PHASE1
#if OP3_KERNEL_PHASE1 == 1
    const uint32_t *s = p+0x3A8U/4U;
    if (s[0] != 0x45474150U || s[1] != 0U || s[2] != 0x21722EU ||
        s[3] != 0x26F000U || s[4] != 0x218000U || s[9] != 0x60000020U) {
        return 0;
    }
#else
    const uint32_t *s = p+0x510U/4U;
    if (s[0] != 0x54494E49U || s[1] != 0U || s[2] != 0x4A472U ||
        s[3] != 0x4D9000U || s[4] != 0x4B000U || s[9] != 0x62000020U) {
        return 0;
    }
#endif
#elif defined(OP3_KERNEL_BUGCHECK) || defined(OP3_KERNEL_IDLE)
    // Verify the exact executable .text extent before using its zero padding.
    const uint32_t *s = p+0x1F0U/4U;
    if (s[0] != 0x7865742EU || s[1] != 0x74U || s[2] != 0x1CAE34U ||
        s[3] != 0x1000U || s[4] != 0x1CB000U || s[9] != 0x68000020U) {
        return 0;
    }
#elif defined(OP3_KERNEL_RESUME)
    // The tenth section after .text is PAGELK. Check its executable extent
    // before using the aligned padding after VirtualSize at delta 0xF600.
    const uint32_t *s = p+0x380U/4U;
    if (s[0] != 0x45474150U || s[1] != 0x00004B4CU || s[2] != 0xF5A4U ||
        s[3] != IMAGE_ENTRY_RVA || s[4] != 0x10000U || s[9] != 0x60000020U) {
        return 0;
    }
#endif
    return (p[0] & 0xFFFFU) == 0x5A4DU && p[0x3CU/4U] == 0xF8U &&
           p[0xF8U/4U] == 0x4550U && p[0xFCU/4U] == 0x001801C4U &&
           p[0x100U/4U] == 0x58BA5872U && p[0x120U/4U] == (IMAGE_ENTRY_RVA|1U) &&
           p[0x148U/4U] == 0x580000U;
#endif
}

static EXT void sync_entry(uint32_t *entry, uint32_t count) {
    uint32_t lo = (uint32_t)(uintptr_t)entry & ~63U;
    uint32_t hi = (uint32_t)(uintptr_t)(entry+count);
    for (uint32_t addr = lo; addr < hi; addr += 64U) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(addr) : "memory");
    }
    uint32_t zero = 0;
    __asm__ volatile("dsb sy\n mcr p15, 0, %0, c7, c5, 0\n mcr p15, 0, %0, c7, c5, 6\n dsb sy\n isb"
                     :: "r"(zero) : "memory");
}

EXT void op3_kernel_trace_restore(void) {
#ifdef OP3_KERNEL_LPB_DATA_ALIAS
    if (armed_loader_entry) {
        uint32_t *loader_padding = (uint32_t *)((uintptr_t)armed_loader_entry+LPB_CAVE_DELTA);
        uint32_t words = ((uintptr_t)op3_lpb_alias_stub_end-(uintptr_t)op3_lpb_alias_stub)/4U;
        write_patch_word(armed_loader_entry, image_entry_signature[0]);
        sync_entry(armed_loader_entry, 1);
        for (uint32_t i = 0; i < words; ++i) {
            loader_padding[i] = 0U;
        }
        sync_entry(loader_padding, words);
        armed_loader_entry = 0;
    }
#endif
    if (!armed_entry) {
        return;
    }
#ifdef OP3_KERNEL_PADDING
    write_patch_word(armed_entry,saved_entry_word);
    sync_entry(armed_entry, 1);
    uint32_t *padding = (uint32_t *)((uintptr_t)armed_entry+OP3_NT_CAVE_DELTA);
    uint32_t words = stub_offset(op3_nt_entry_stub_end)/4U;
    for (uint32_t i = 0; i < words; ++i) {
        padding[i] = 0U;
    }
    sync_entry(padding, words);
#else
    for (uint32_t i = 0; i < armed_words; ++i) {
        armed_entry[i] = saved_entry[i];
    }
#ifdef OP3_KERNEL_HALFWORD_MARKER
    ((uint16_t *)armed_entry)[-1] = saved_marker_halfword;
#endif
    sync_entry(armed_entry, armed_words);
#endif
    armed_entry = 0;
}

static EXT uint32_t mapped_loader_page(uint32_t address, uint32_t bytes, uint32_t stride) {
    for (uint32_t pos = 0; pos+stride <= bytes; pos += stride) {
        const uint64_t *desc = (const uint64_t *)((const uint8_t *)map_buffer+pos);
        uint32_t type = (uint32_t)desc[0];
        if (type >= 1U && type <= 4U && address >= desc[1] &&
            ((address-desc[1]) >> 12) < desc[3]) {
            return 1;
        }
    }
    return 0;
}

EXT uint32_t op3_kernel_trace_arm(uint8_t *bs, uint32_t original_key) {
    get_memory_map_fn get = *(get_memory_map_fn *)(bs+0x28U);
    uint32_t bytes = sizeof(map_buffer), key = 0, stride = 0, version = 0;
    if (get(&bytes, map_buffer, &key, &stride, &version) != 0U ||
        bytes > sizeof(map_buffer) || stride < 40U || stride > bytes ||
        (stride & 7U) != 0U) {
        return MEMORY_MAP_FAILED;
    }
    if (key != original_key) {
        return MEMORY_MAP_CHANGED;
    }

    uint32_t *entry = 0;
    uint32_t budget = 0x40000U;        // 1 GiB across eligible EFI descriptors
    for (uint32_t pos = 0; pos+stride <= bytes; pos += stride) {
        const uint64_t *desc = (const uint64_t *)((const uint8_t *)map_buffer+pos);
        uint32_t type = (uint32_t)desc[0];
        if (type < 1U || type > 4U || desc[1] < 0x40000000ULL || desc[1] >= 0x100000000ULL) {
            continue;                // Loader and boot-services code/data only.
        }
        uint64_t max_pages = (0x100000000ULL-desc[1]) >> 12;
        uint32_t pages = (uint32_t)(desc[3] < max_pages ? desc[3] : max_pages);
        if (pages > budget) {
            return SCAN_LIMIT;
        }
        budget -= pages;
        uint32_t page = (uint32_t)desc[1];
        for (uint32_t i = 0; i < pages; ++i, page += PAGE_BYTES) {
            if (page > 0xFFFFFFFFU-IMAGE_ENTRY_RVA || !identity_access(page, 0) ||
                !matching_header((const uint32_t *)(uintptr_t)page)) {
                continue;
            }
            uint32_t candidate = page+IMAGE_ENTRY_RVA;
            if (!mapped_loader_page(candidate, bytes, stride) || !identity_access(candidate, 1)) {
                continue;
            }
            uint32_t *p = (uint32_t *)(uintptr_t)candidate;
            uint32_t match = 1;
            for (uint32_t j = 0; j < sizeof(image_entry_signature)/sizeof(image_entry_signature[0]); ++j) {
                match &= p[j] == image_entry_signature[j];
            }
#if defined(OP3_KERNEL_SECOND_INIT_RETURN) || defined(OP3_KERNEL_SECOND_INIT_CALL)
            match &= p[0xA8U/4U] == 0x26C4F8C5U && p[0xACU/4U] == 0xF003462BU &&
                     p[0xB0U/4U] == 0x6968FFF1U && p[0xB4U/4U] == 0xF29FB908U;
#elif defined(OP3_KERNEL_DEBUG_RETURN)
            match &= p[0x68U/4U] == 0x69536CCAU && p[0x6CU/4U] == 0xF24EB90BU &&
                     p[0x70U/4U] == 0xB664FC43U && p[0x74U/4U] == 0xF04FBF00U;
#elif defined(OP3_KERNEL_INIT_RETURN)
            match &= p[0x60U/4U] == 0xFF24F003U && p[0x64U/4U] == 0x46212000U &&
                     p[0x68U/4U] == 0x69536CCAU && p[0x6CU/4U] == 0xF24EB90BU;
#endif
            if (match) {
                if (entry && entry != p) {
                    return KERNEL_AMBIGUOUS;
                }
                entry = p;
            }
        }
    }
    if (!entry) {
        return KERNEL_NOT_FOUND;
    }
#ifdef OP3_KERNEL_LPB_DATA_ALIAS
    uint32_t *loader_entry = entry;
#endif
#if defined(OP3_KERNEL_UFS) && defined(OP3_UFS_SITE)
    uint32_t adapter = (uint32_t)(uintptr_t)entry-IMAGE_ENTRY_RVA+OP3_UFS_SITE;
    if (!mapped_loader_page(adapter, bytes, stride) || !identity_access(adapter, 1)) {
        return KERNEL_NOT_FOUND;
    }
    entry = (uint32_t *)(uintptr_t)adapter;
    if (read_patch_word(entry) != OP3_UFS_WORD0 || read_patch_word(entry+1) != OP3_UFS_WORD1 ||
        read_patch_word(entry+2) != OP3_UFS_WORD2 || read_patch_word(entry+3) != OP3_UFS_WORD3) {
        return KERNEL_NOT_FOUND;
    }
#elif defined(OP3_KERNEL_PHASE1)
#if defined(OP3_NT_PHASE1_RVA)
    const uint32_t checkpoint = OP3_NT_PHASE1_RVA;
#elif OP3_KERNEL_PHASE1 == 1
    const uint32_t checkpoint = 0x3602E0U;
#else
    const uint32_t checkpoint = 0x4EE26CU;
#endif
    uint32_t phase1 = (uint32_t)(uintptr_t)entry-IMAGE_ENTRY_RVA+checkpoint;
    if (!mapped_loader_page(phase1, bytes, stride) || !identity_access(phase1, 1)) {
        return KERNEL_NOT_FOUND;
    }
    entry = (uint32_t *)(uintptr_t)phase1;
#if defined(OP3_NT_PHASE1_RVA)
    if (entry[0] != OP3_NT_PHASE1_WORD0 || entry[1] != OP3_NT_PHASE1_WORD1
#ifdef OP3_NT_PHASE1_WORD2
        || entry[2] != OP3_NT_PHASE1_WORD2 || entry[3] != OP3_NT_PHASE1_WORD3
#endif
    ) {
        return KERNEL_NOT_FOUND;
    }
#elif OP3_KERNEL_PHASE1 == 1
    if (entry[0] != 0x483CE92DU || entry[1] != 0x0B10F10DU ||
        entry[2] != 0x46044B11U || entry[3] != 0x681B2100U) {
        return KERNEL_NOT_FOUND;
    }
#else
    if (entry[0] != 0xFE46F00FU || entry[1] != 0xB1186FB0U ||
        entry[2] != 0xF398F7D8U || entry[3] != 0xE0004605U) {
        return KERNEL_NOT_FOUND;
    }
#endif
#elif defined(OP3_KERNEL_IDLE)
    uint32_t idle = (uint32_t)(uintptr_t)entry-IMAGE_ENTRY_RVA+0x23170U;
    if (!mapped_loader_page(idle, bytes, stride) || !identity_access(idle, 1)) {
        return KERNEL_NOT_FOUND;
    }
    entry = (uint32_t *)(uintptr_t)idle;
    if (entry[0] != 0x0E00F04FU || entry[1] != 0x4800E92DU ||
        entry[2] != 0xE01146EBU || entry[3] != 0x06DCF894U) {
        return KERNEL_NOT_FOUND;
    }
#elif defined(OP3_KERNEL_BUGCHECK) || defined(OP3_KERNEL_FPU_CHECK)
#ifdef OP3_KERNEL_BUGCHECK
#ifdef OP3_KERNEL_BUGCHECK_COMMON
    const uint32_t bugcheck_rva = 0x122E34U;
#else
    const uint32_t bugcheck_rva = 0xCEB4CU;
#endif
    uint32_t bugcheck = (uint32_t)(uintptr_t)entry-IMAGE_ENTRY_RVA+bugcheck_rva;
    if (!mapped_loader_page(bugcheck, bytes, stride) || !identity_access(bugcheck, 1)) {
        return KERNEL_NOT_FOUND;
    }
    entry = (uint32_t *)(uintptr_t)bugcheck;
#ifdef OP3_KERNEL_BUGCHECK_COMMON
    if (entry[0] != 0x4FF0E92DU || entry[1] != 0x0B1CF10DU ||
        entry[2] != 0x7D2BF5ADU || entry[3] != 0x9BB54698U) {
        return KERNEL_NOT_FOUND;
    }
#else
    if (entry[0] != 0x481EE92DU || entry[1] != 0x0B10F10DU ||
        entry[2] != 0x94012400U || entry[3] != 0x94009C06U) {
        return KERNEL_NOT_FOUND;
    }
#endif
#else
    uint32_t address = (uint32_t)(uintptr_t)entry-IMAGE_ENTRY_RVA+0x2630B0U;
    if (!mapped_loader_page(address, bytes, stride) || !identity_access(address, 1)) {
        return KERNEL_NOT_FOUND;
    }
    entry = (uint32_t *)(uintptr_t)address;
    if (entry[0] != 0x650CF8D3U || entry[1] != 0x0F80F016U ||
        entry[2] != 0xEEF6D109U || entry[3] != 0xEEF73A10U) {
        return KERNEL_NOT_FOUND;
    }
#endif
#endif
#ifdef OP3_KERNEL_PADDING
    uint32_t address = (uint32_t)(uintptr_t)entry;
    uint32_t code_size = stub_offset(op3_nt_entry_stub_end);
    if (code_size == 0U || (code_size & 3U) != 0U) {
        return INVALID_STUB;
    }
    if (address > UINT32_MAX-OP3_NT_CAVE_DELTA) {
        return PADDING_UNAVAILABLE;
    }
    uint32_t cave_address = address+OP3_NT_CAVE_DELTA;
    if (code_size > 0x1000U-(cave_address & 0xFFFU)) {
        return INVALID_STUB;
    }
    if (!mapped_loader_page(cave_address, bytes, stride) || !identity_access(cave_address, 1)) {
        return PADDING_UNAVAILABLE;
    }
    uint32_t *padding = (uint32_t *)(uintptr_t)cave_address;
    for (uint32_t i = 0; i < code_size/4U; ++i) {
        if (padding[i] != 0U) {
            return PADDING_UNAVAILABLE;
        }
    }
#ifdef OP3_KERNEL_LPB_DATA_ALIAS
    uint32_t loader_address = (uint32_t)(uintptr_t)loader_entry;
    uint32_t loader_cave = loader_address+LPB_CAVE_DELTA;
    uint32_t loader_bytes = (uintptr_t)op3_lpb_alias_stub_end-(uintptr_t)op3_lpb_alias_stub;
    if (loader_cave < loader_address || !loader_bytes || (loader_bytes & 3U) != 0U ||
        loader_bytes > PAGE_BYTES-(loader_cave & (PAGE_BYTES-1U)) ||
        !mapped_loader_page(loader_cave, bytes, stride) || !identity_access(loader_cave, 1U)) {
        return PADDING_UNAVAILABLE;
    }
    uint32_t *loader_padding = (uint32_t *)(uintptr_t)loader_cave;
    for (uint32_t i = 0; i < loader_bytes/4U; ++i) {
        if (loader_padding[i] != 0U) {
            return PADDING_UNAVAILABLE;
        }
    }
    for (uint32_t i = 0; i < loader_bytes/4U; ++i) {
        loader_padding[i] = op3_lpb_alias_stub[i];
    }
    uint32_t loader_resume = (uintptr_t)op3_lpb_alias_resume-(uintptr_t)op3_lpb_alias_stub;
    loader_padding[loader_resume/4U] = thumb_branch(loader_cave+loader_resume,loader_address+4U);
    uint32_t mpidr;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(mpidr));
    uint32_t mpidr_offset = (uintptr_t)op3_lpb_alias_mpidr-(uintptr_t)op3_lpb_alias_stub;
    loader_padding[mpidr_offset/4U] = mpidr & 0xFFFFFFU;
    sync_entry(loader_padding, loader_bytes/4U);
    write_patch_word(loader_entry, thumb_branch(loader_address,loader_cave));
    sync_entry(loader_entry, 1);
    armed_loader_entry = loader_entry;
#endif
    for (uint32_t i = 0; i < code_size/4U; ++i) {
        padding[i] = op3_nt_entry_stub[i];
    }
    saved_entry_word = read_patch_word(entry);
#ifdef OP3_KERNEL_SMSS_FILE
    uint32_t continuation = stub_offset(op3_nt_resume_create_file);
#if OP3_NT_PROCESS_SYSCALL_REPLAY == 6
    uint32_t resume_address = address+6U;
#else
    uint32_t resume_address = address+4U;
#endif
    padding[continuation/4U] = thumb_branch(cave_address+continuation,resume_address);
#endif
#ifdef OP3_NT_WININIT_RETURN
    uint32_t wininit_native = stub_offset(op3_nt_wininit_native);
    padding[wininit_native/4U] = thumb_branch(cave_address+wininit_native,address+6U);
#endif
#ifdef OP3_KERNEL_RESUME
    uint32_t at_entry = stub_offset(op3_nt_resume_entry_branch);
    uint32_t at_next = stub_offset(op3_nt_resume_next_branch);
    padding[stub_offset(op3_nt_resume_original_word)/4U] = saved_entry_word;
    padding[at_entry/4U] = thumb_branch(cave_address+at_entry, address);
    padding[at_next/4U] = thumb_branch(cave_address+at_next, address+4U);
#endif
    sync_entry(padding, code_size/4U);
    write_patch_word(entry,thumb_branch(address,cave_address));
    armed_entry = entry;
    sync_entry(entry, 1);
#else
    uint32_t words = (uint32_t)(((uintptr_t)op3_nt_entry_stub_end-(uintptr_t)op3_nt_entry_stub)/4U);
    if (words == 0U || words > sizeof(saved_entry)/sizeof(saved_entry[0])) {
        return INVALID_STUB;
    }
#if defined(OP3_KERNEL_POST_ENTRY) || defined(OP3_KERNEL_INIT_RETURN) || defined(OP3_KERNEL_HALFWORD_MARKER)
    // Keep the original instructions up to the checkpoint and their literal
    // pool intact. The first referenced literal is at entry +0xF4.
    if (words > (0xF4U-PATCH_OFFSET)/4U) {
        return INVALID_STUB;
    }
    entry += PATCH_OFFSET/4U;
#endif
    for (uint32_t i = 0; i < words; ++i) {
        saved_entry[i] = entry[i];
        entry[i] = op3_nt_entry_stub[i];
    }
#ifdef OP3_KERNEL_HALFWORD_MARKER
    // A 16-bit NOP leads into the word-aligned timer. Both locations lie
    // on the cache line covered by sync_entry below.
    uint16_t *marker = (uint16_t *)entry-1;
    saved_marker_halfword = *marker;
    *marker = 0xBF00U;
#endif
    armed_entry = entry;
    armed_words = words;
    sync_entry(entry, words);
#endif
#ifdef OP3_KERNEL_HALFWORD_MARKER
    return (uint32_t)(uintptr_t)marker;
#else
    return (uint32_t)(uintptr_t)entry;
#endif
}
