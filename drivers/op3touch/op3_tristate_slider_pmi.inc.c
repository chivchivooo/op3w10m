/*
 * op3_tristate_slider_pmi.inc.c — OnePlus 3 (MSM8996 / PM8994) tri-state alert
 * slider reader for op3touch.sys (32-bit W10M WDM).
 *
 * Verified against OP3 DTB (/tmp/op3_dtb00.dts L6336-6364, L15527-15536),
 * OnePlus kernel drivers/gpio/qpnp-pin.c, and DSDT PM01 (0 consumers on pins
 * 0x0618/0x0620/0x0628):
 *   Top    = Silent  : PM8994 GPIO 6 (gpio@c500, SID 0 -> PPID 0x00C5), levels (0,1,1)
 *   Middle = Priority: PM8994 GPIO 4 (gpio@c300, SID 0 -> PPID 0x00C3), levels (1,0,1)
 *   Bottom = Ring    : PM8994 GPIO 5 (gpio@c400, SID 0 -> PPID 0x00C4), levels (1,1,0)
 *
 * OP3 DTB pin configuration (applied once at IRP_MN_START_DEVICE via SPMI CHNLS,
 * then CHNLS pages are immediately unmapped; runtime polling is 100% OBSRVR RO):
 *   - MODE_CTL     (+0x40): 0x00 (QPNP_PIN_MODE_DIG_IN = 0, src_sel = 0, invert = 0)
 *   - DIG_VIN_CTL  (+0x41): 0x02 (QPNP_PIN_VIN2 = 1.8 V, bits [2:0])
 *   - DIG_PULL_CTL (+0x42): 0x00 (QPNP_PIN_PULL_UP_30 = 30 uA internal pull-up, bits [2:0])
 *   - EN_CTL       (+0x46): 0x80 (QPNP_PIN_MASTER_ENABLE = 1, bit 7)
 *
 * Safety rules:
 *   - NEVER maps or accesses SPMI_CNFG (0x0400A000 / 0x0400A700).
 *   - Verifies PERPH_TYPE (+0x04) == 0x10 (Q_GPIO_TYPE) on each pin before writing.
 *   - All writes are read-modify-write preserving reserved bits, done once at init,
 *     with immediate CHNLS unmap afterward (0 persistent write mappings, 0 runtime writes).
 *   - Emits NO HID / input events (telemetry only: SliderInit/SliderBootCfg/
 *     SliderPostCfg/SliderPos/SliderRaw).
 *   - Debounced: a new position must be read on 2 consecutive polls before commit.
 */

#ifndef OP3_TRISTATE_SLIDER_PMI_INC_C
#define OP3_TRISTATE_SLIDER_PMI_INC_C

#define OP3_SLIDER_SPMI_CORE_PHYS         0x0400F000ULL
#define OP3_SLIDER_SPMI_CORE_SIZE         0x00001000U
#define OP3_SLIDER_SPMI_CHNLS_PHYS        0x04400000ULL
#define OP3_SLIDER_SPMI_OBSRVR_PHYS       0x04C00000ULL
#define OP3_SLIDER_SPMI_APID_STRIDE       0x00008000ULL
#define OP3_SLIDER_SPMI_CH_MAP_SIZE       0x00001000U
#define OP3_SLIDER_PAGE_RO_NOCACHE        0x00000202U
#define OP3_SLIDER_PAGE_RW_NOCACHE        0x00000204U

#define OP3_SLIDER_SPMI_CORE_VERSION      0x000U
#define OP3_SLIDER_SPMI_VERSION_V2_MIN    0x20010000U
#define OP3_SLIDER_SPMI_REG_CHNL(apid)    (0x800U + 4U * (apid))
#define OP3_SLIDER_SPMI_MAX_APIDS         512U

#define OP3_SLIDER_SPMI_CH_CMD            0x00U
#define OP3_SLIDER_SPMI_CH_STATUS         0x08U
#define OP3_SLIDER_SPMI_CH_WDATA0         0x10U
#define OP3_SLIDER_SPMI_CH_RDATA0         0x18U
#define OP3_SLIDER_SPMI_OP_EXT_WRITEL     0U
#define OP3_SLIDER_SPMI_OP_EXT_READL      1U
#define OP3_SLIDER_SPMI_STATUS_DONE       (1U << 0)
#define OP3_SLIDER_SPMI_STATUS_ERR_MASK   0x0EU
#define OP3_SLIDER_SPMI_POLL_MAX_US       100U

#define OP3_SLIDER_PPID_MUTE              0x00C5U /* top    = PM8994 GPIO 6 */
#define OP3_SLIDER_PPID_DND               0x00C3U /* middle = PM8994 GPIO 4 */
#define OP3_SLIDER_PPID_NORMAL            0x00C4U /* bottom = PM8994 GPIO 5 */

#define OP3_SLIDER_GPIO_REG_TYPE          0x04U   /* expected 0x10 (Q_GPIO_TYPE) */
#define OP3_SLIDER_GPIO_REG_SUBTYPE       0x05U   /* 0x10/0x11 = LV/MV, others = 4CH/8CH */
#define OP3_SLIDER_GPIO_REG_STATUS1       0x08U   /* bit 0 = pin input level */
#define OP3_SLIDER_GPIO_REG_MODE_CTL      0x40U   /* mode=0 (DIG_IN), src=0, inv=0 */
#define OP3_SLIDER_GPIO_REG_DIG_VIN_CTL   0x41U   /* bits [2:0] = VIN2 (0x02, 1.8V) */
#define OP3_SLIDER_GPIO_REG_DIG_PULL_CTL  0x42U   /* bits [2:0] = PULL_UP_30 (0x00) */
#define OP3_SLIDER_GPIO_REG_EN_CTL        0x46U   /* bit 7 = PERPH_EN (0x80) */

#define OP3_SLIDER_GPIO_TYPE_EXPECTED     0x10U
#define OP3_SLIDER_GPIO_SUBTYPE_LV        0x10U
#define OP3_SLIDER_GPIO_SUBTYPE_MV        0x11U

#define OP3_SLIDER_GPIO_MODE_MASK_STD     0x7FU   /* mode[6:4] | src[3:1] | inv[0] */
#define OP3_SLIDER_GPIO_MODE_MASK_LVMV    0x03U   /* LV/MV mode[1:0] */
#define OP3_SLIDER_GPIO_MODE_DIG_IN       0x00U
#define OP3_SLIDER_GPIO_VIN_MASK          0x07U
#define OP3_SLIDER_GPIO_VIN2              0x02U   /* OP3 DTB qcom,vin-sel = <0x02> */
#define OP3_SLIDER_GPIO_PULL_MASK         0x07U
#define OP3_SLIDER_GPIO_PULL_UP_30        0x00U   /* OP3 DTB qcom,pull = <0x00> (30 uA) */
#define OP3_SLIDER_GPIO_EN_MASK           0x80U
#define OP3_SLIDER_GPIO_EN_ON             0x80U

#define OP3_SLIDER_POS_UNKNOWN            0U
#define OP3_SLIDER_POS_MUTE               1U
#define OP3_SLIDER_POS_DND                2U
#define OP3_SLIDER_POS_NORMAL             3U
#define OP3_SLIDER_POS_UNCONFIGURED       4U

#define OP3_SLIDER_INIT_ERR_CORE_MAP      0xEEEE0001U
#define OP3_SLIDER_INIT_ERR_ARB_VER       0xEEEE0002U
#define OP3_SLIDER_INIT_ERR_PPID          0xEEEE0003U
#define OP3_SLIDER_INIT_ERR_OBS_MAP       0xEEEE0004U

#define OP3_SLIDER_DEBOUNCE_SAMPLES       2U
#define OP3_SLIDER_MAX_RAW_LOGS           32U

_Static_assert(OP3_SLIDER_PPID_MUTE   == 0x00C5U, "Alert Slider Silent must be PM8994 GPIO6 (0x00C5)");
_Static_assert(OP3_SLIDER_PPID_DND    == 0x00C3U, "Alert Slider Priority must be PM8994 GPIO4 (0x00C3)");
_Static_assert(OP3_SLIDER_PPID_NORMAL == 0x00C4U, "Alert Slider Ring must be PM8994 GPIO5 (0x00C4)");
_Static_assert(OP3_SLIDER_SPMI_MAX_APIDS <= 512U, "APIDs must pack into 9 bits for SliderInit");
_Static_assert(OP3_SLIDER_GPIO_VIN2 == 0x02U && OP3_SLIDER_GPIO_PULL_UP_30 == 0x00U,
               "OP3 DTB requires VIN2 (0x02) + 30 uA pull-up (0x00)");

#if defined(__arm__) || defined(__thumb__)
#define OP3_SLIDER_DSB() __asm__ volatile("dsb sy" ::: "memory")
#else
#define OP3_SLIDER_DSB() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#endif

#ifndef OP3_SLIDER_MAP_IO
#define OP3_SLIDER_MAP_IO(phys, sz, prot)   MmMapIoSpaceEx((phys), (sz), (prot))
#define OP3_SLIDER_UNMAP_IO(ptr, sz)        MmUnmapIoSpace((PVOID)(ptr), (sz))
#endif

#ifndef OP3_SLIDER_STALL_US
#define OP3_SLIDER_STALL_US(us)             KeStallExecutionProcessor((us))
#endif

#ifndef OP3_SLIDER_LOG_DWORD
#define OP3_SLIDER_LOG_DWORD(name, val)     reg_log_dword((name), (val))
#endif

#ifndef OP3_SLIDER_MMIO_RD
static inline ULONG op3_slider_mmio_rd(const volatile ULONG *base, ULONG off) {
    return base[off >> 2];
}
static inline void op3_slider_mmio_wr(volatile ULONG *base, ULONG off, ULONG val) {
    base[off >> 2] = val;
    OP3_SLIDER_DSB();
}
#define OP3_SLIDER_MMIO_RD(base, off)       op3_slider_mmio_rd((base), (off))
#define OP3_SLIDER_MMIO_WR(base, off, val)  op3_slider_mmio_wr((base), (off), (val))
#endif

typedef struct {
    volatile ULONG *obs_mute;
    volatile ULONG *obs_dnd;
    volatile ULONG *obs_normal;
    USHORT          apid_mute;
    USHORT          apid_dnd;
    USHORT          apid_normal;
    UCHAR           ok;
    UCHAR           committed;     /* 1 after first debounced commit */
    UCHAR           stable_pos;    /* last committed position */
    UCHAR           pending_pos;
    UCHAR           pending_count;
    UCHAR           raw_logs;
    ULONG           last_raw;      /* last logged raw register snapshot */
    ULONG           changes;       /* committed position changes after boot */
    ULONG           read_errors;
} OP3_TRISTATE_SLIDER_CTX;

static int op3_slider_spmi_readb(volatile ULONG *obs, UCHAR reg, UCHAR *out) {
    if (!obs) return -1;
    ULONG cmd = (OP3_SLIDER_SPMI_OP_EXT_READL << 27) | (((ULONG)reg & 0xFFU) << 4) | 0U;
    OP3_SLIDER_MMIO_WR(obs, OP3_SLIDER_SPMI_CH_CMD, cmd);
    for (ULONG i = 0; i < OP3_SLIDER_SPMI_POLL_MAX_US; ++i) {
        OP3_SLIDER_STALL_US(1U);
        ULONG st = OP3_SLIDER_MMIO_RD(obs, OP3_SLIDER_SPMI_CH_STATUS);
        if (st == 0U) continue;
        if ((st & OP3_SLIDER_SPMI_STATUS_ERR_MASK) != 0U ||
            (st & OP3_SLIDER_SPMI_STATUS_DONE) == 0U) {
            return -2;
        }
        *out = (UCHAR)(OP3_SLIDER_MMIO_RD(obs, OP3_SLIDER_SPMI_CH_RDATA0) & 0xFFU);
        return 0;
    }
    return -3;
}

static int op3_slider_spmi_writeb(volatile ULONG *ch, UCHAR reg, UCHAR val) {
    if (!ch) return -1;
    OP3_SLIDER_MMIO_WR(ch, OP3_SLIDER_SPMI_CH_WDATA0, (ULONG)val & 0xFFU);
    ULONG cmd = (OP3_SLIDER_SPMI_OP_EXT_WRITEL << 27) | (((ULONG)reg & 0xFFU) << 4) | 0U;
    OP3_SLIDER_MMIO_WR(ch, OP3_SLIDER_SPMI_CH_CMD, cmd);
    for (ULONG i = 0; i < OP3_SLIDER_SPMI_POLL_MAX_US; ++i) {
        OP3_SLIDER_STALL_US(1U);
        ULONG st = OP3_SLIDER_MMIO_RD(ch, OP3_SLIDER_SPMI_CH_STATUS);
        if (st == 0U) continue;
        if ((st & OP3_SLIDER_SPMI_STATUS_ERR_MASK) != 0U ||
            (st & OP3_SLIDER_SPMI_STATUS_DONE) == 0U) {
            return -2;
        }
        return 0;
    }
    return -3;
}

static int op3_slider_spmi_masked_writeb(volatile ULONG *obs, volatile ULONG *ch,
                                         UCHAR reg, UCHAR mask, UCHAR val) {
    UCHAR cur = 0U;
    int rc = op3_slider_spmi_readb(obs, reg, &cur);
    if (rc != 0) return rc;
    UCHAR next = (UCHAR)((cur & (UCHAR)(~mask)) | (val & mask));
    if (next == cur) return 0;
    return op3_slider_spmi_writeb(ch, reg, next);
}

/* One-time OP3 DTB input + 30 uA pull-up + VIN2 + EN_CTL programming on a single
 * PM8994 GPIO APID. Maps CHNLS briefly, verifies Q_GPIO_TYPE (0x10), applies RMW
 * writes, and unmaps CHNLS unconditionally before returning. */
static int op3_slider_config_pin(volatile ULONG *obs, USHORT apid,
                                 ULONG *boot_snap, ULONG *post_snap) {
    UCHAR ptype = 0U, psub = 0U;
    if (op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_TYPE, &ptype) != 0 ||
        op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_SUBTYPE, &psub) != 0 ||
        ptype != OP3_SLIDER_GPIO_TYPE_EXPECTED) {
        return -10;
    }
    UCHAR b40 = 0U, b41 = 0U, b42 = 0U, b46 = 0U;
    (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_MODE_CTL,     &b40);
    (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_DIG_VIN_CTL,  &b41);
    (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_DIG_PULL_CTL, &b42);
    (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_EN_CTL,       &b46);
    if (boot_snap) {
        *boot_snap = (ULONG)b40 | ((ULONG)b41 << 8) | ((ULONG)b42 << 16) | ((ULONG)b46 << 24);
    }

    volatile ULONG *ch = (volatile ULONG *)OP3_SLIDER_MAP_IO(
        OP3_SLIDER_SPMI_CHNLS_PHYS + ((ULONGLONG)(ULONG)apid * OP3_SLIDER_SPMI_APID_STRIDE),
        OP3_SLIDER_SPMI_CH_MAP_SIZE, OP3_SLIDER_PAGE_RW_NOCACHE);
    if (!ch) return -11;

    UCHAR mode_mask = (psub == OP3_SLIDER_GPIO_SUBTYPE_LV || psub == OP3_SLIDER_GPIO_SUBTYPE_MV)
        ? OP3_SLIDER_GPIO_MODE_MASK_LVMV : OP3_SLIDER_GPIO_MODE_MASK_STD;
    int rc = op3_slider_spmi_masked_writeb(obs, ch, OP3_SLIDER_GPIO_REG_MODE_CTL,
                                           mode_mask, OP3_SLIDER_GPIO_MODE_DIG_IN);
    if (rc == 0) {
        rc = op3_slider_spmi_masked_writeb(obs, ch, OP3_SLIDER_GPIO_REG_DIG_VIN_CTL,
                                           OP3_SLIDER_GPIO_VIN_MASK, OP3_SLIDER_GPIO_VIN2);
    }
    if (rc == 0) {
        rc = op3_slider_spmi_masked_writeb(obs, ch, OP3_SLIDER_GPIO_REG_DIG_PULL_CTL,
                                           OP3_SLIDER_GPIO_PULL_MASK, OP3_SLIDER_GPIO_PULL_UP_30);
    }
    if (rc == 0) {
        rc = op3_slider_spmi_masked_writeb(obs, ch, OP3_SLIDER_GPIO_REG_EN_CTL,
                                           OP3_SLIDER_GPIO_EN_MASK, OP3_SLIDER_GPIO_EN_ON);
    }
    OP3_SLIDER_UNMAP_IO(ch, OP3_SLIDER_SPMI_CH_MAP_SIZE);

    if (post_snap) {
        UCHAR p40 = 0U, p41 = 0U, p42 = 0U, p46 = 0U;
        (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_MODE_CTL,     &p40);
        (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_DIG_VIN_CTL,  &p41);
        (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_DIG_PULL_CTL, &p42);
        (void)op3_slider_spmi_readb(obs, OP3_SLIDER_GPIO_REG_EN_CTL,       &p46);
        *post_snap = (ULONG)p40 | ((ULONG)p41 << 8) | ((ULONG)p42 << 16) | ((ULONG)p46 << 24);
    }
    return rc;
}

static __attribute__((noinline)) void op3_tristate_slider_stop(OP3_TRISTATE_SLIDER_CTX *s) {
    if (!s) return;
    if (s->obs_mute)   { OP3_SLIDER_UNMAP_IO(s->obs_mute,   OP3_SLIDER_SPMI_CH_MAP_SIZE); s->obs_mute = 0; }
    if (s->obs_dnd)    { OP3_SLIDER_UNMAP_IO(s->obs_dnd,    OP3_SLIDER_SPMI_CH_MAP_SIZE); s->obs_dnd = 0; }
    if (s->obs_normal) { OP3_SLIDER_UNMAP_IO(s->obs_normal, OP3_SLIDER_SPMI_CH_MAP_SIZE); s->obs_normal = 0; }
    s->ok = 0U;
}

/* Pure decode of the three STATUS1 bit-0 levels (active-low, exactly one low). */
static inline UCHAR op3_slider_decode(UCHAR lvl_mute, UCHAR lvl_dnd, UCHAR lvl_normal) {
    UCHAR m = (UCHAR)(lvl_mute == 0U);
    UCHAR d = (UCHAR)(lvl_dnd == 0U);
    UCHAR n = (UCHAR)(lvl_normal == 0U);
    if (m && !d && !n) return OP3_SLIDER_POS_MUTE;
    if (!m && d && !n) return OP3_SLIDER_POS_DND;
    if (!m && !d && n) return OP3_SLIDER_POS_NORMAL;
    return OP3_SLIDER_POS_UNKNOWN;
}

/* Called once during IRP_MN_START_DEVICE at PASSIVE_LEVEL. Logs SliderInit. */
static __attribute__((noinline)) BOOLEAN op3_tristate_slider_init(OP3_TRISTATE_SLIDER_CTX *s) {
    if (!s) return 0U;
    UCHAR *p = (UCHAR *)s;
    for (ULONG i = 0; i < (ULONG)sizeof(*s); ++i) p[i] = 0U;

    const volatile ULONG *core = (const volatile ULONG *)OP3_SLIDER_MAP_IO(
        OP3_SLIDER_SPMI_CORE_PHYS, OP3_SLIDER_SPMI_CORE_SIZE, OP3_SLIDER_PAGE_RO_NOCACHE);
    if (!core) {
        OP3_SLIDER_LOG_DWORD(L"SliderInit", OP3_SLIDER_INIT_ERR_CORE_MAP);
        return 0U;
    }
    ULONG ver = OP3_SLIDER_MMIO_RD(core, OP3_SLIDER_SPMI_CORE_VERSION);
    int32_t a_mute = -1, a_dnd = -1, a_norm = -1;
    if (ver >= OP3_SLIDER_SPMI_VERSION_V2_MIN) {
        for (ULONG apid = 0; apid < OP3_SLIDER_SPMI_MAX_APIDS; ++apid) {
            ULONG ppid = (OP3_SLIDER_MMIO_RD(core, OP3_SLIDER_SPMI_REG_CHNL(apid)) >> 8) & 0xFFFU;
            if (ppid == OP3_SLIDER_PPID_MUTE   && a_mute < 0) a_mute = (int32_t)apid;
            if (ppid == OP3_SLIDER_PPID_DND    && a_dnd  < 0) a_dnd  = (int32_t)apid;
            if (ppid == OP3_SLIDER_PPID_NORMAL && a_norm < 0) a_norm = (int32_t)apid;
        }
    }
    OP3_SLIDER_UNMAP_IO(core, OP3_SLIDER_SPMI_CORE_SIZE);
    if (ver < OP3_SLIDER_SPMI_VERSION_V2_MIN) {
        OP3_SLIDER_LOG_DWORD(L"SliderInit", OP3_SLIDER_INIT_ERR_ARB_VER);
        return 0U;
    }
    if (a_mute < 0 || a_dnd < 0 || a_norm < 0) {
        OP3_SLIDER_LOG_DWORD(L"SliderInit", OP3_SLIDER_INIT_ERR_PPID);
        return 0U;
    }

    s->apid_mute   = (USHORT)a_mute;
    s->apid_dnd    = (USHORT)a_dnd;
    s->apid_normal = (USHORT)a_norm;
    s->obs_mute   = (volatile ULONG *)OP3_SLIDER_MAP_IO(
        OP3_SLIDER_SPMI_OBSRVR_PHYS + ((ULONGLONG)(ULONG)a_mute * OP3_SLIDER_SPMI_APID_STRIDE),
        OP3_SLIDER_SPMI_CH_MAP_SIZE, OP3_SLIDER_PAGE_RW_NOCACHE);
    s->obs_dnd    = (volatile ULONG *)OP3_SLIDER_MAP_IO(
        OP3_SLIDER_SPMI_OBSRVR_PHYS + ((ULONGLONG)(ULONG)a_dnd  * OP3_SLIDER_SPMI_APID_STRIDE),
        OP3_SLIDER_SPMI_CH_MAP_SIZE, OP3_SLIDER_PAGE_RW_NOCACHE);
    s->obs_normal = (volatile ULONG *)OP3_SLIDER_MAP_IO(
        OP3_SLIDER_SPMI_OBSRVR_PHYS + ((ULONGLONG)(ULONG)a_norm * OP3_SLIDER_SPMI_APID_STRIDE),
        OP3_SLIDER_SPMI_CH_MAP_SIZE, OP3_SLIDER_PAGE_RW_NOCACHE);
    if (!s->obs_mute || !s->obs_dnd || !s->obs_normal) {
        op3_tristate_slider_stop(s);
        OP3_SLIDER_LOG_DWORD(L"SliderInit", OP3_SLIDER_INIT_ERR_OBS_MAP);
        return 0U;
    }

    /* Configure OP3 DTB input mode + VIN2 (1.8V) + 30 uA pull-up + EN_CTL once at boot;
     * failure is non-fatal (logs SliderCfgErr and still keeps OBSRVR telemetry active). */
    ULONG boot_cfg = 0U, post_cfg = 0U;
    int rc_m = op3_slider_config_pin(s->obs_mute,   s->apid_mute,   &boot_cfg, &post_cfg);
    int rc_d = op3_slider_config_pin(s->obs_dnd,    s->apid_dnd,    0, 0);
    int rc_n = op3_slider_config_pin(s->obs_normal, s->apid_normal, 0, 0);
    OP3_SLIDER_LOG_DWORD(L"SliderBootCfg", boot_cfg);
    OP3_SLIDER_LOG_DWORD(L"SliderPostCfg", post_cfg);
    if (rc_m != 0 || rc_d != 0 || rc_n != 0) {
        OP3_SLIDER_LOG_DWORD(L"SliderCfgErr",
            (((ULONG)(-rc_m) & 0xFFU) << 16) |
            (((ULONG)(-rc_d) & 0xFFU) << 8)  |
            ((ULONG)(-rc_n) & 0xFFU));
    } else {
        /* Allow 30 uA pull-up to charge open-contact capacitance before first poll. */
        OP3_SLIDER_STALL_US(100U);
    }

    s->ok = 1U;
    /* bit31 = OK, bits 26..18 = APID(top), 17..9 = APID(middle), 8..0 = APID(bottom) */
    OP3_SLIDER_LOG_DWORD(L"SliderInit", 0x80000000U |
        (((ULONG)s->apid_mute & 0x1FFU) << 18) |
        (((ULONG)s->apid_dnd & 0x1FFU) << 9) |
        ((ULONG)s->apid_normal & 0x1FFU));
    return 1U;
}

/* One poll: returns position (0..4) and the raw snapshot
 * raw = en_top<<24 | en_mid<<16 | en_bot<<8 | lvl_bot<<2 | lvl_mid<<1 | lvl_top. */
static UCHAR op3_tristate_slider_read(OP3_TRISTATE_SLIDER_CTX *s, ULONG *raw_out) {
    *raw_out = 0xFFFFFFFFU;
    if (!s || !s->ok) return OP3_SLIDER_POS_UNKNOWN;
    UCHAR en1 = 0U, en2 = 0U, en3 = 0U, st1 = 0U, st2 = 0U, st3 = 0U;
    if (op3_slider_spmi_readb(s->obs_mute,   OP3_SLIDER_GPIO_REG_EN_CTL, &en1) != 0 ||
        op3_slider_spmi_readb(s->obs_dnd,    OP3_SLIDER_GPIO_REG_EN_CTL, &en2) != 0 ||
        op3_slider_spmi_readb(s->obs_normal, OP3_SLIDER_GPIO_REG_EN_CTL, &en3) != 0 ||
        op3_slider_spmi_readb(s->obs_mute,   OP3_SLIDER_GPIO_REG_STATUS1, &st1) != 0 ||
        op3_slider_spmi_readb(s->obs_dnd,    OP3_SLIDER_GPIO_REG_STATUS1, &st2) != 0 ||
        op3_slider_spmi_readb(s->obs_normal, OP3_SLIDER_GPIO_REG_STATUS1, &st3) != 0) {
        return OP3_SLIDER_POS_UNKNOWN;
    }
    *raw_out = ((ULONG)en1 << 24) | ((ULONG)en2 << 16) | ((ULONG)en3 << 8) |
               ((ULONG)(st3 & 1U) << 2) | ((ULONG)(st2 & 1U) << 1) | (ULONG)(st1 & 1U);
    if (((en1 & 0x80U) == 0U) || ((en2 & 0x80U) == 0U) || ((en3 & 0x80U) == 0U)) {
        return OP3_SLIDER_POS_UNCONFIGURED;
    }
    return op3_slider_decode((UCHAR)(st1 & 1U), (UCHAR)(st2 & 1U), (UCHAR)(st3 & 1U));
}

/* Poll from op3_fpc_thread (~4 Hz) at PASSIVE_LEVEL. Telemetry only, no input injection. */
static __attribute__((noinline)) UCHAR op3_tristate_slider_tick(OP3_TRISTATE_SLIDER_CTX *s) {
    if (!s || !s->ok) return 0U;
    ULONG raw = 0U;
    UCHAR pos = op3_tristate_slider_read(s, &raw);
    if (raw == 0xFFFFFFFFU) {
        s->read_errors++;
        if (s->read_errors == 4U) OP3_SLIDER_LOG_DWORD(L"SliderReadErr", s->read_errors);
        s->pending_count=0U; s->pending_pos=0U;
        return 0U;
    }
    if (raw != s->last_raw && s->raw_logs < OP3_SLIDER_MAX_RAW_LOGS) {
        s->last_raw = raw;
        s->raw_logs++;
        OP3_SLIDER_LOG_DWORD(L"SliderRaw", raw);
    }
    if (pos < 1U || pos > 3U) { s->pending_count=0U; s->pending_pos=0U; return 0U; }

    if (pos == s->pending_pos) {
        if (s->pending_count < 255U) s->pending_count++;
    } else {
        s->pending_pos = pos;
        s->pending_count = 1U;
    }
    if (s->pending_count < OP3_SLIDER_DEBOUNCE_SAMPLES) return 0U;
    if (s->committed && pos == s->stable_pos) return pos;

    if (!s->committed) {
        s->committed = 1U;
        OP3_SLIDER_LOG_DWORD(L"SliderBootPos", (ULONG)pos);
    } else {
        s->changes++;
        OP3_SLIDER_LOG_DWORD(L"SliderChanges", s->changes);
    }
    s->stable_pos = pos;
    OP3_SLIDER_LOG_DWORD(L"SliderPos", (ULONG)pos);
    return pos;
}

#endif /* OP3_TRISTATE_SLIDER_PMI_INC_C */
