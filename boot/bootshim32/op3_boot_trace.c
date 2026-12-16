/* Temporary DXE boot checkpoints. This does not change BCD or disk contents. */
#include <stdint.h>

#define EXT __attribute__((section(".dxe_ext.text")))
#define EXT_RO __attribute__((section(".dxe_ext.rodata")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

typedef uint32_t (*start_image_fn)(void *, uint32_t *, uint16_t **);
typedef uint32_t (*exit_boot_services_fn)(void *, uint32_t);
typedef uint32_t (*handle_protocol_fn)(void *, const void *, void **);
typedef uint32_t (*calc_crc_fn)(const void *, uint32_t, uint32_t *);
typedef uint32_t (*create_event_fn)(uint32_t, uint32_t, void (*)(void *, void *), void *, void **);
typedef uint32_t (*set_timer_fn)(void *, uint32_t, uint64_t);
typedef uint32_t (*close_event_fn)(void *);

enum {
    BOOT_ARM = 1U,
    MOBILE_STARTUP = 2U,
    WINDOWS_LOADER = 4U,
    BS_CREATE_EVENT = 0x34U,
    BS_SET_TIMER = 0x38U,
    BS_CLOSE_EVENT = 0x44U,
    BS_HANDLE_PROTOCOL = 0x58U,
    BS_START_IMAGE = 0x74U,
    BS_EXIT_BOOT_SERVICES = 0x80U,
    BS_CALCULATE_CRC32 = 0xB8U,
};

static const uint32_t loaded_image_guid[] EXT_RO = {
    0x5B1B31A1U, 0x11D29562U, 0xA0003F8EU, 0x3B7269C9U
};
static const char name_bootarm[] EXT_RO = "bootarm.efi";
static const char name_bootmgfw[] EXT_RO = "bootmgfw.efi";
static const char name_mobile[] EXT_RO = "mobilestartup.efi";
static const char name_winload[] EXT_RO = "winload.efi";
static const char msg_start[] EXT_RO = "BOOTARM START";
static const char msg_return[] EXT_RO = "BOOTARM RETURN";
#ifdef OP3_KERNEL_TRACE
#ifdef OP3_KERNEL_SECOND_INIT_RETURN
static const char msg_armed[] EXT_RO = "NT SECOND INIT ARMED";
#elif defined(OP3_KERNEL_BUGCHECK)
static const char msg_armed[] EXT_RO = "NT BUGCHECK ARMED";
#elif defined(OP3_KERNEL_IDLE)
static const char msg_armed[] EXT_RO = "NT IDLE ARMED";
#elif defined(OP3_KERNEL_PHASE1)
static const char msg_armed[] EXT_RO = "NT PHASE 1 ARMED";
#elif defined(OP3_KERNEL_UFS)
static const char msg_armed[] EXT_RO = "STORUFS ARMED";
#elif defined(OP3_KERNEL_FPU_CHECK)
static const char msg_armed[] EXT_RO = "NT FPU CHECK ARMED";
#elif defined(OP3_KERNEL_SECOND_INIT_CALL)
static const char msg_armed[] EXT_RO = "NT BEFORE SECOND INIT";
#elif defined(OP3_KERNEL_DEBUG_RETURN)
static const char msg_armed[] EXT_RO = "NT DEBUG RETURN ARMED";
#elif defined(OP3_KERNEL_INIT_RETURN)
static const char msg_armed[] EXT_RO = "NT INIT RETURN ARMED";
#elif defined(OP3_KERNEL_POST_ENTRY)
static const char msg_armed[] EXT_RO = "NT ENTRY PLUS 4 ARMED";
#else
static const char msg_armed[] EXT_RO = "NT ENTRY PROBE ARMED";
#endif
static const char msg_unarmed[] EXT_RO = "NT ENTRY PROBE OFF";
extern uint32_t op3_kernel_trace_arm(uint8_t *, uint32_t);
extern void op3_kernel_trace_restore(void);
#endif
#if defined(OP3_KERNEL_GUARD) || defined(OP3_WINDOWS_BOOT_GUARD)
#ifdef OP3_GUARD_RESERVED
extern int32_t op3_reset_guard_start(uint32_t seconds, void *physical_base);
#else
extern int32_t op3_reset_guard_start(uint32_t seconds);
#endif
extern void op3_reset_guard_secondary(uint32_t seconds) __attribute__((noreturn));
#endif
#if !defined(OP3_KERNEL_TRACE) && !defined(OP3_WINDOWS_BOOT)
static const char msg_exit[] EXT_RO = "EXIT BOOT SERVICES";
#endif
#ifndef OP3_WINDOWS_BOOT
static const char msg_deadline[] EXT_RO = "BOOTARM TIMEOUT";
#endif

static uint8_t *boot_services EXT_RW = 0;
static start_image_fn native_start EXT_RW = 0;
#if !defined(OP3_WINDOWS_BOOT) || defined(OP3_WINDOWS_BOOT_GUARD)
static exit_boot_services_fn native_exit EXT_RW = 0;
#endif
static uint32_t images_seen EXT_RW = 0;

extern void op3_boot_trace_card(const char *, uint32_t, uint32_t);
extern void op3_boot_trace_reboot(uint32_t seconds) __attribute__((noreturn));

#ifdef OP3_GUARD_RESERVED
typedef uint32_t (*allocate_reserved_fn)(uint32_t, uint32_t, uint32_t, uint64_t *);
extern const uint8_t op3_reset_guard_blob_end[];
static void *guard_base EXT_RW = 0;

EXT uint32_t op3_reserve_reset_guard(const uint8_t *bs) {
    if (guard_base) {
        return 0;
    }
    const uint8_t *blob = (const uint8_t *)(uintptr_t)op3_reset_guard_secondary;
    uint32_t length = (uint32_t)((uintptr_t)op3_reset_guard_blob_end-(uintptr_t)blob);
    if (!length || length > 4096U) {
        return 0x80000002U;
    }
    allocate_reserved_fn allocate = *(allocate_reserved_fn *)(bs+0x20U);
    uint64_t address = UINT32_MAX;
    uint32_t status = allocate(1U,0U,1U,&address);
    if (status != 0U) {
        return status;
    }
    uint8_t *page = (uint8_t *)(uintptr_t)address;
    for (uint32_t i = 0; i < length; ++i) {
        page[i] = blob[i];
    }
    for (uint32_t i = 0; i < length; i += 64U) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(page+i) : "memory");
    }
    __asm__ volatile("dsb sy\n isb" ::: "memory");
    guard_base = page;
    return 0;
}
#endif

static EXT uint32_t basename_is(const uint8_t *name, uint32_t length, const char *want) {
    uint32_t start = 0;
    uint32_t end = 0;
    for (; end+1U < length; end += 2U) {
        uint32_t ch = name[end];
        if (name[end+1U] != 0U) {
            continue;
        }
        if (ch == 0U) {
            break;
        }
        if (ch == '\\' || ch == '/') {
            start = end+2U;
        }
    }
    for (uint32_t pos = start; pos < end; pos += 2U, ++want) {
        uint32_t ch = name[pos];
        if (ch >= 'A' && ch <= 'Z') {
            ch += 'a'-'A';
        }
        if (!*want || name[pos+1U] != 0U || ch != (uint8_t)*want) {
            return 0;
        }
    }
    return *want == 0;
}

static EXT uint32_t image_kind(void *handle) {
    handle_protocol_fn get = *(handle_protocol_fn *)(boot_services+BS_HANDLE_PROTOCOL);
    uint8_t *loaded = 0;
    if (get(handle, loaded_image_guid, (void **)&loaded) != 0U || !loaded) {
        return 0;
    }
    const uint8_t *path = *(const uint8_t **)(loaded+16U);
    for (uint32_t remaining = 4096U; path && remaining >= 4U;) {
        uint32_t len = path[2] | ((uint32_t)path[3] << 8);
        if (len < 4U || len > remaining || path[0] == 0x7FU) {
            break;
        }
        if (path[0] == 4U && path[1] == 4U) {
            if (basename_is(path+4U, len-4U, name_bootarm) || basename_is(path+4U, len-4U, name_bootmgfw)) {
                return BOOT_ARM;
            }
            if (basename_is(path+4U, len-4U, name_mobile)) {
                return MOBILE_STARTUP;
            }
            if (basename_is(path+4U, len-4U, name_winload)) {
                return WINDOWS_LOADER;
            }
        }
        path += len;
        remaining -= len;
    }
    return 0;
}

#ifndef OP3_WINDOWS_BOOT
static EXT void trace_timeout(void *event, void *context) {
    (void)event;
    (void)context;
    op3_boot_trace_card(msg_deadline, images_seen, 0);
    op3_boot_trace_reboot(4U);
}

static EXT void *arm_probe_deadline(void) {
    create_event_fn create = *(create_event_fn *)(boot_services+BS_CREATE_EVENT);
    set_timer_fn set_timer = *(set_timer_fn *)(boot_services+BS_SET_TIMER);
    close_event_fn close = *(close_event_fn *)(boot_services+BS_CLOSE_EVENT);
    void *event = 0;
    if (create(0x80000200U, 8U, trace_timeout, 0, &event) != 0U) {
        return 0;
    }
    if (set_timer(event, 2U, 20U*10000000ULL) == 0U) {
        return event;
    }
    close(event);
    return 0;
}
#endif

static EXT uint32_t trace_start_image(void *handle, uint32_t *exit_size, uint16_t **exit_data) {
    uint32_t kind = image_kind(handle);
    images_seen |= kind;
    if (kind != BOOT_ARM) {
        return native_start(handle, exit_size, exit_data);
    }
#ifdef OP3_TOUCH_PROBE
    extern void op3_touch_probe(const uint8_t *);
    op3_touch_probe(boot_services);
#endif
#ifdef OP3_TOUCH_ENABLE
    extern void op3_touch_hw_init(const uint8_t *);
    op3_touch_hw_init(boot_services);
#endif
#ifdef OP3_GUARD_RESERVED
    uint32_t guard_status = op3_reserve_reset_guard(boot_services);
    if (guard_status != 0U) {
        static const char failed[] EXT_RO = "RESET GUARD RESERVE FAILED";
        op3_boot_trace_card(failed, guard_status, 0);
        op3_boot_trace_reboot(5U);
    }
#endif
#ifdef OP3_WINDOWS_ACPI
    extern uint32_t op3_acpi_install(const uint8_t *);
    uint32_t acpi_status = op3_acpi_install(boot_services);
    if (acpi_status != 0U) {
        static const char failed[] EXT_RO = "ACPI INSTALL FAILED";
        op3_boot_trace_card(failed, acpi_status, 0);
        op3_boot_trace_reboot(5U);
    }
#endif
#ifdef OP3_ACPI_AUDIT
    extern void op3_acpi_audit_show(void) __attribute__((noreturn));
    op3_acpi_audit_show();
#endif
#ifndef OP3_WINDOWS_BOOT
    void *deadline = arm_probe_deadline();
#endif
#ifdef OP3_GUARD_PREBOOT
    int32_t guard_status_start = op3_reset_guard_start(75U,guard_base);
    if (guard_status_start != 0) {
        static const char failed[] EXT_RO = "RESET GUARD START FAILED";
        op3_boot_trace_card(failed, (uint32_t)guard_status_start, 0);
        op3_boot_trace_reboot(5U);
    }
#endif
    op3_boot_trace_card(msg_start, images_seen, 0);
    uint32_t status = native_start(handle, exit_size, exit_data);
#ifdef OP3_WINDOWS_BOOT
    op3_boot_trace_card(msg_return, images_seen, status);
    return status;
#else
    if (deadline) {
        close_event_fn close = *(close_event_fn *)(boot_services+BS_CLOSE_EVENT);
        close(deadline);
    }
    op3_boot_trace_card(msg_return, images_seen, status);
    op3_boot_trace_reboot(2U);
#endif
}

#if !defined(OP3_WINDOWS_BOOT) || defined(OP3_WINDOWS_BOOT_GUARD)
#ifdef OP3_WINDOWS_DATA_ALIAS
static EXT uint32_t alias_miss_delay(uint32_t status) {
#ifdef OP3_WINDOWS_DATA_ALIAS_WIDE
    switch (status) {
    case 5U: return 45U; // No matching SYSTEM bin.
    case 6U: return 53U; // Expected bin found but the values differ or are read-only.
    case 4U: return 61U; // Two matching copies.
    default: return 69U;
    }
#else
    (void)status;
    return 45U;
#endif
}
#endif
static EXT uint32_t trace_exit_boot_services(void *handle, uint32_t map_key) {
#ifdef OP3_WINDOWS_DATA_ALIAS
    extern uint32_t op3_data_alias_prepare(const uint8_t *, uint32_t);
    extern void op3_data_alias_restore(void);
    static const char alias_ok[] EXT_RO = "DATA ALIAS APPLIED";
    static const char alias_off[] EXT_RO = "DATA ALIAS NOT FOUND";
    uint32_t aliases = op3_data_alias_prepare(boot_services, map_key);
    op3_boot_trace_card(aliases >= 0x40000000U ? alias_ok : alias_off, images_seen, aliases);
#endif
#ifdef OP3_KERNEL_TRACE
#ifdef OP3_KERNEL_LPB_DATA_ALIAS
    const uint32_t kernel_guard_seconds = 60U;
#else
    const uint32_t kernel_guard_seconds = 32U;
#endif
    uint32_t entry = op3_kernel_trace_arm(boot_services, map_key);
    op3_boot_trace_card(entry >= 0x40000000U ? msg_armed : msg_unarmed, images_seen, entry);
    uint32_t status = native_exit(handle, map_key);
    if (status != 0U) {
        op3_kernel_trace_restore();
#ifdef OP3_WINDOWS_DATA_ALIAS
        op3_data_alias_restore();
#endif
    }
#ifdef OP3_KERNEL_GUARD
    // Arm only once the real service succeeds. A stale map key must leave
    // secondary processors alone so the loader can retry ExitBootServices.
#ifdef OP3_GUARD_RESERVED
#ifdef OP3_WINDOWS_DATA_ALIAS
    else if (aliases < 0x40000000U && entry >= 0x40000000U) {
        if (!guard_base || op3_reset_guard_start(alias_miss_delay(aliases),guard_base) != 0) {
            op3_boot_trace_reboot(4U);
        }
    }
#endif
    else if (entry < 0x40000000U || !guard_base || op3_reset_guard_start(kernel_guard_seconds,guard_base) != 0) {
        op3_boot_trace_reboot(4U);
    }
#else
    else if (entry < 0x40000000U || op3_reset_guard_start(32U) != 0) {
        op3_reset_guard_secondary(4U);
    }
#endif
#endif
    return status;
#elif defined(OP3_WINDOWS_BOOT_GUARD)
#ifdef OP3_CI_DEV
    extern uint32_t op3_ci_dev_prepare(const uint8_t *, uint32_t);
    extern void op3_ci_dev_restore(void);
    uint32_t ci_site = op3_ci_dev_prepare(boot_services, map_key);
#ifdef OP3_BUGCHECK_SHOW
    extern uint32_t op3_bc_prepare(uint32_t, uint8_t *, const uint8_t *);
    extern void op3_bc_restore(void);
    if (ci_site > 0x405C14U) {
        op3_bc_prepare(ci_site - 0x405C14U, (uint8_t *)guard_base, boot_services);
    }
#endif
#else
#ifdef OP3_BUGCHECK_SHOW
#error "OP3_BUGCHECK_SHOW locates ntoskrnl through OP3_CI_DEV"
#endif
#endif
#ifdef OP3_DRVPATCH
    extern uint32_t op3_drvpatch_apply(const uint8_t *);
    extern void op3_drvpatch_restore(void);
    uint32_t dp_applied = op3_drvpatch_apply(boot_services);
#endif
    uint32_t status = native_exit(handle,map_key);
#ifdef OP3_DRVPATCH
    if (status != 0U) {
        op3_drvpatch_restore();
    } else if (dp_applied == 0U) {
        // No patch applied: return to fastboot after 2 + (ARM PE images seen) s.
        extern uint32_t op3_drvpatch_candidates;
        uint32_t c = op3_drvpatch_candidates;
        op3_boot_trace_reboot(2U + (c > 40U ? 40U : c));
    }
#endif
#ifdef OP3_CI_DEV
    if (status != 0U) {
        op3_ci_dev_restore();
#ifdef OP3_BUGCHECK_SHOW
        op3_bc_restore();
#endif
    }
#endif
#ifdef OP3_WINDOWS_DATA_ALIAS
    if (status != 0U) {
        op3_data_alias_restore();
    }
#endif
#if defined(OP3_GUARD_PREBOOT)
    // The guard is already running before the loader calls this service.
#elif defined(OP3_GUARD_RESERVED)
#ifndef OP3_WINDOWS_BOOT_GUARD_SECONDS
#define OP3_WINDOWS_BOOT_GUARD_SECONDS 120U
#endif
    uint32_t guard_seconds = OP3_WINDOWS_BOOT_GUARD_SECONDS;
#ifdef OP3_WINDOWS_DATA_ALIAS
    // Record a miss even when the framebuffer cannot display the final card.
    if (aliases < 0x40000000U) {
        guard_seconds = alias_miss_delay(aliases);
    }
#endif
    if (status == 0U && (!guard_base || op3_reset_guard_start(guard_seconds,guard_base) != 0)) {
        op3_boot_trace_reboot(4U);
    }
#else
    if (status == 0U && op3_reset_guard_start(120U) != 0) {
        op3_reset_guard_secondary(4U);
    }
#endif
    return status;
#else
    (void)handle;
    op3_boot_trace_card(msg_exit, images_seen, map_key);
    // Stop at the boundary. Calling the original may turn off the panel.
    op3_boot_trace_reboot(52U);
#endif
}
#endif

EXT uint32_t op3_boot_trace_install(uint8_t *bs) {
    uint32_t *header = (uint32_t *)bs;
    if (header[0] != 0x544F4F42U || header[1] != 0x56524553U ||
        header[3] < BS_CALCULATE_CRC32+4U || header[3] > 4096U) {
        return 0;
    }
    if (boot_services == bs) {
        return 1;
    }
    start_image_fn *start = (start_image_fn *)(bs+BS_START_IMAGE);
    exit_boot_services_fn *exit = (exit_boot_services_fn *)(bs+BS_EXIT_BOOT_SERVICES);
    calc_crc_fn crc = *(calc_crc_fn *)(bs+BS_CALCULATE_CRC32);
    if (!*start || !*exit || !crc) {
        return 0;
    }
    native_start = *start;
#if !defined(OP3_WINDOWS_BOOT) || defined(OP3_WINDOWS_BOOT_GUARD)
    native_exit = *exit;
#endif
    uint32_t old_crc = header[4];
    boot_services = bs;
    *start = trace_start_image;
#if !defined(OP3_WINDOWS_BOOT) || defined(OP3_WINDOWS_BOOT_GUARD)
    *exit = trace_exit_boot_services;
#endif
    header[4] = 0;
    if (crc(bs, header[3], &header[4]) == 0U) {
        return 1;
    }
    *start = native_start;
#if !defined(OP3_WINDOWS_BOOT) || defined(OP3_WINDOWS_BOOT_GUARD)
    *exit = native_exit;
#endif
    header[4] = old_crc;
    boot_services = 0;
    return 0;
}
