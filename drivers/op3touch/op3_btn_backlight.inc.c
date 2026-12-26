/*
 * op3_btn_backlight.inc.c — OnePlus 3 (MSM8996 / PMI8994) Capacitive Button
 * Backlight Controller for op3touch.sys (32-bit Windows 10 Mobile WDM).
 *
 * Hardware proof (OP3 /tmp/op3_dtb00.dts lines 6244-6257, 6977, 7139-7166 &
 * OP3 stock kernel arch/arm64/boot/dts/15801_PVT/msm-pmi8994.dtsi:148-164,
 * drivers/leds/leds-qpnp.c:191-214, 865-1005, 3006-3051, 4082-4086):
 *   - PMIC: PMI8994 on SPMI Slave ID (SID) = 2
 *   - Peripheral: MPP4 at 0xA300 (PID = 0xA3 -> PPID = 0x02A3)
 *   - Node: qcom,leds@a300 -> qcom,led_mpp_3 ("button-backlight")
 *   - Mode: manual current sink (mode-ctrl = 0x60, source-sel = 0x01,
 *     vin-ctrl = 0x00 [VIN0], current-setting = 5 mA [SINK_CTRL = 0x00]).
 *
 * SPMI PMIC Arbiter v2 conflict proof (drivers/spmi/spmi-pmic-arb.c &
 * disassembled HP Windows ARM32 qcspmi8996.sys / qcpmicgpio8996.sys /
 * qcpmic8996.sys / qchwnled8996.sys + Run 108 SYSTEM.replayed & DSDT):
 *   - MSM8996 uses PMIC Arbiter v2 (EE = 0), where each PPID maps to a
 *     dedicated per-APID 4 KB observer page (0x04C00000 + 0x8000*apid) and
 *     dedicated per-APID 4 KB owner write page (0x04400000 + 0x8000*apid).
 *   - No ACPI device or Windows driver claims or touches PPID 0x02A3
 *     (HWN0 qchwnled8996.sys uses SID 3 PID 0xD0 = 0x03D0; HWN1 uses 0x03C0;
 *     PM02 qcpmicgpio8996.sys only touches connected GpioIo pins 0xC1/C2/C9
 *     and GpioInt 0x0E00, and its StartController @ 0x40c950 is a no-op).
 *
 * Real-time / non-blocking design:
 *   - op3_poll_thread NEVER touches SPMI MMIO, spinlocks, or registry I/O;
 *     it updates lock-free atomic flags (nav_held, activity_seq) in ~2 ns.
 *   - All SPMI MMIO transactions (~6-10 us on state edges only; 0 MMIO when
 *     steady ON or OFF) execute at PASSIVE_LEVEL on CPU0 inside op3_fpc_thread.
 *   - Zero runtime ZwFlushKey / registry writes after IRP_MN_START_DEVICE.
 */

#ifndef OP3_BTN_BACKLIGHT_INC_C
#define OP3_BTN_BACKLIGHT_INC_C

/* ---- MSM8996 SPMI PMIC Arbiter v2 constants ----
 * Note: NEVER map/read SPMI_CNFG (0x0400A000 / 0x0400A700): TZ/XPU locks CNFG
 * from Non-Secure EL1 on OnePlus 3 (qcspmi8996.sys & op3_touch_probe.c only
 * touch CORE 0x0400F000, CHNLS 0x04400000, and OBSRVR 0x04C00000; PPID 0x02A3
 * is HLOS EE=0 in OP3 devcfg and denied writes safely set STATUS.DENIED=4). */
#define OP3_SPMI_CORE_PHYS            0x0400F000ULL
#define OP3_SPMI_CORE_SIZE            0x00001000U
#define OP3_SPMI_CHNLS_PHYS           0x04400000ULL
#define OP3_SPMI_OBSRVR_PHYS          0x04C00000ULL
#define OP3_SPMI_APID_STRIDE          0x00008000ULL
#define OP3_SPMI_CH_MAP_SIZE          0x00001000U
#define OP3_SPMI_PAGE_RO_NOCACHE      0x00000202U /* PAGE_READONLY | PAGE_NOCACHE */

#define OP3_SPMI_CORE_VERSION         0x000U
#define OP3_SPMI_VERSION_V2_MIN       0x20010000U
#define OP3_SPMI_CORE_REG_CHNL(apid)  (0x800U + 4U * (apid))
#define OP3_SPMI_MAX_APIDS            512U

/* Per-APID channel offsets (EE 0 = +0x000) */
#define OP3_SPMI_CH_CMD               0x00U
#define OP3_SPMI_CH_STATUS            0x08U
#define OP3_SPMI_CH_WDATA0            0x10U
#define OP3_SPMI_CH_RDATA0            0x18U

#define OP3_SPMI_OP_EXT_WRITEL        0U
#define OP3_SPMI_OP_EXT_READL         1U
#define OP3_SPMI_STATUS_DONE          (1U << 0)
#define OP3_SPMI_STATUS_ERR_MASK      0x0EU /* FAILURE(2) | DENIED(4) | DROPPED(8) */
#define OP3_SPMI_POLL_MAX_US          64U

/* ---- PMI8994 MPP4 (SID 2, PID 0xA3 -> PPID 0x02A3) LED registers ---- */
#define OP3_BTN_LED_SID               2U
#define OP3_BTN_LED_PID               0xA3U
#define OP3_BTN_LED_PPID              ((OP3_BTN_LED_SID << 8) | OP3_BTN_LED_PID) /* 0x02A3 */

#define OP3_MPP_REG_TYPE              0x04U
#define OP3_MPP_REG_SUBTYPE           0x05U
#define OP3_MPP_REG_STATUS1           0x08U
#define OP3_MPP_REG_MODE_CTRL         0x40U
#define OP3_MPP_REG_VIN_CTRL          0x41U
#define OP3_MPP_REG_EN_CTRL           0x46U
#define OP3_MPP_REG_SINK_CTRL         0x4CU

#define OP3_MPP_TYPE_EXPECTED         0x11U /* Q_MPP_TYPE */
#define OP3_MPP_SUBTYPE_4CH_NO_SINK   0x05U
#define OP3_MPP_SUBTYPE_ULT_NO_SINK   0x06U

#define OP3_MPP_MODE_MASK             0x7FU
#define OP3_MPP_MODE_SINK             0x60U /* qcom,mode-ctrl = <0x60> (6 << 4) */
#define OP3_MPP_SRC_ENABLE            0x01U /* qcom,source-sel = <0x01> */
#define OP3_MPP_MODE_ON               (OP3_MPP_MODE_SINK | OP3_MPP_SRC_ENABLE) /* 0x61 */
#define OP3_MPP_MODE_OFF              0x00U /* LED_MPP_MODE_DISABLE */

#define OP3_MPP_VIN_MASK              0x07U /* Q_REG_VIN_MASK (bits 2:0) */
#define OP3_MPP_VIN_DEFAULT           0x00U /* VIN0 (VPH_PWR, stock OP3 DTB) */

#define OP3_MPP_EN_MASK               0x80U
#define OP3_MPP_EN_ON                 0x80U /* LED_MPP_EN_ENABLE */
#define OP3_MPP_EN_OFF                0x00U /* LED_MPP_EN_DISABLE */

#define OP3_MPP_SINK_MASK             0x07U
#define OP3_BTN_LED_CURRENT_MA        5U    /* qcom,current-setting = <0x05> (5 mA stock) */
#define OP3_BTN_LED_SINK_CODE         ((OP3_BTN_LED_CURRENT_MA / 5U) - 1U) /* 0x00 = 5 mA */

/* Auto-off timeout after physical button release: 4.0 s in 100-ns interrupt-time ticks */
#ifndef OP3_BTN_LED_TIMEOUT_100NS
#define OP3_BTN_LED_TIMEOUT_100NS     40000000ULL
#endif

#define OP3_BTN_LED_MAX_ERR_STREAK    4U

_Static_assert(OP3_BTN_LED_PPID == 0x02A3U, "PMI8994 MPP4 PPID must be 0x02A3");
_Static_assert(OP3_BTN_LED_CURRENT_MA == 5U, "Stock OP3 button-backlight current must be 5 mA");
_Static_assert(OP3_BTN_LED_SINK_CODE == 0x00U, "5 mA must encode to SINK_CTRL 0x00");
_Static_assert(OP3_MPP_MODE_ON == 0x61U, "MPP current-sink manual ON mode must be 0x61");

/* ---- Overridable hooks for host unit testing (zero overhead on ARM32 WDM) ---- */
#if defined(__arm__) || defined(__thumb__)
#define OP3_BTN_DSB() __asm__ volatile("dsb sy" ::: "memory")
#else
#define OP3_BTN_DSB() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#endif

#ifndef OP3_BTN_MAP_IO
#define OP3_BTN_MAP_IO(phys, sz, prot) MmMapIoSpaceEx((phys), (sz), (prot))
#define OP3_BTN_UNMAP_IO(ptr, sz)      MmUnmapIoSpace((PVOID)(ptr), (sz))
#endif

#ifndef OP3_BTN_STALL_US
#define OP3_BTN_STALL_US(us)           KeStallExecutionProcessor((us))
#endif

#ifndef OP3_BTN_LOG_DWORD
#define OP3_BTN_LOG_DWORD(name, val)   reg_log_dword((name), (val))
#endif

#ifndef OP3_BTN_MMIO_RD
static inline ULONG op3_btn_mmio_rd(const volatile ULONG *base, ULONG off) {
    return base[off >> 2];
}
static inline void op3_btn_mmio_wr(volatile ULONG *base, ULONG off, ULONG val) {
    base[off >> 2] = val;
    OP3_BTN_DSB();
}
#define OP3_BTN_MMIO_RD(base, off)      op3_btn_mmio_rd((base), (off))
#define OP3_BTN_MMIO_WR(base, off, val) op3_btn_mmio_wr((base), (off), (val))
#endif

typedef struct {
    volatile ULONG *spmi_obsrvr;    /* 0x04C00000 + 0x8000*apid (4 KB, EE 0 read) */
    volatile ULONG *spmi_chnls;     /* 0x04400000 + 0x8000*apid (4 KB, EE 0 write) */
    USHORT          apid;
    BOOLEAN         ok;
    BOOLEAN         is_on;

    /* Lock-free single-writer SeqLock (op3_poll_thread -> op3_fpc_thread) */
    volatile ULONG  keys_enabled;   /* 1 = active, 0 = disabled via HID Feature/Deactivate */
    volatile ULONG  nav_held;       /* 1 while S1302 Back/Search or FPC Home report held */
    volatile ULONG  activity_seq;   /* odd during update, even when committed */
    volatile ULONG  ev_ts_lo;       /* low 32 bits of press/release 100-ns timestamp */
    volatile ULONG  ev_ts_hi;       /* high 32 bits of press/release 100-ns timestamp */
    UCHAR           prev_nav_mask;  /* owned exclusively by op3_poll_thread */
    UCHAR           err_streak;     /* owned exclusively by op3_fpc_thread */
    USHORT          pad0;

    /* Consumer state (owned exclusively by op3_fpc_thread, and op3_stop_hw after join) */
    ULONG           seen_seq;
    ULONGLONG       off_deadline_100ns;
    ULONG           on_count;
    ULONG           off_count;
    ULONG           err_count;
} OP3_BTN_LED;

static int op3_btn_spmi_readb(OP3_BTN_LED *b, UCHAR reg, UCHAR *out) {
    volatile ULONG *rd_ch = b->spmi_obsrvr;
    if (!rd_ch) return -1;
    ULONG cmd = (OP3_SPMI_OP_EXT_READL << 27) | (((ULONG)reg & 0xFFU) << 4) | 0U;
    OP3_BTN_MMIO_WR(rd_ch, OP3_SPMI_CH_CMD, cmd);
    /* Match qcspmi8996.sys (0x402276): 1 us initial stall crosses the 19.2 MHz
     * SPMI clock domain so a stale pre-command DONE=1 is never sampled. */
    for (ULONG i = 0; i < OP3_SPMI_POLL_MAX_US; ++i) {
        OP3_BTN_STALL_US(1U);
        ULONG st = OP3_BTN_MMIO_RD(rd_ch, OP3_SPMI_CH_STATUS);
        if (st == 0U) continue;
        if ((st & OP3_SPMI_STATUS_ERR_MASK) != 0U || (st & OP3_SPMI_STATUS_DONE) == 0U) {
            return -2;
        }
        *out = (UCHAR)(OP3_BTN_MMIO_RD(rd_ch, OP3_SPMI_CH_RDATA0) & 0xFFU);
        return 0;
    }
    return -3;
}

static int op3_btn_spmi_writeb(OP3_BTN_LED *b, UCHAR reg, UCHAR val) {
    volatile ULONG *wr_ch = b->spmi_chnls;
    if (!wr_ch) return -1;
    OP3_BTN_MMIO_WR(wr_ch, OP3_SPMI_CH_WDATA0, (ULONG)val & 0xFFU);
    ULONG cmd = (OP3_SPMI_OP_EXT_WRITEL << 27) | (((ULONG)reg & 0xFFU) << 4) | 0U;
    OP3_BTN_MMIO_WR(wr_ch, OP3_SPMI_CH_CMD, cmd);
    for (ULONG i = 0; i < OP3_SPMI_POLL_MAX_US; ++i) {
        OP3_BTN_STALL_US(1U);
        ULONG st = OP3_BTN_MMIO_RD(wr_ch, OP3_SPMI_CH_STATUS);
        if (st == 0U) continue;
        if ((st & OP3_SPMI_STATUS_ERR_MASK) != 0U || (st & OP3_SPMI_STATUS_DONE) == 0U) {
            return -2;
        }
        return 0;
    }
    return -3;
}

static int op3_btn_spmi_masked_writeb(OP3_BTN_LED *b, UCHAR reg, UCHAR mask, UCHAR val) {
    UCHAR cur = 0U;
    int rc = op3_btn_spmi_readb(b, reg, &cur);
    if (rc != 0) return rc;
    UCHAR next = (UCHAR)((cur & (UCHAR)~mask) | (val & mask));
    return op3_btn_spmi_writeb(b, reg, next);
}

/* Exact register sequence from OP3 drivers/leds/leds-qpnp.c qpnp_mpp_set():
 *   ON  (5 mA): SINK_CTRL(0x4C)[2:0]=0x00 -> MODE_CTRL(0x40)[6:0]=0x61 -> EN_CTRL(0x46)[7]=0x80
 *   OFF       : MODE_CTRL(0x40)[6:0]=0x00 -> EN_CTRL(0x46)[7]=0x00
 */
static int op3_btn_led_hw_set(OP3_BTN_LED *b, BOOLEAN turn_on) {
    if (!b->ok) return -1;
    int rc;
    if (turn_on) {
        rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_SINK_CTRL,
                                        OP3_MPP_SINK_MASK, OP3_BTN_LED_SINK_CODE);
        if (rc != 0) return rc;
        rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_MODE_CTRL,
                                        OP3_MPP_MODE_MASK, OP3_MPP_MODE_ON);
        if (rc != 0) return rc;
        rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_EN_CTRL,
                                        OP3_MPP_EN_MASK, OP3_MPP_EN_ON);
        return rc;
    } else {
        rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_MODE_CTRL,
                                        OP3_MPP_MODE_MASK, OP3_MPP_MODE_OFF);
        int rc2 = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_EN_CTRL,
                                             OP3_MPP_EN_MASK, OP3_MPP_EN_OFF);
        return (rc != 0) ? rc : rc2;
    }
}

/* Called once during IRP_MN_START_DEVICE at PASSIVE_LEVEL. */
static __attribute__((minsize)) void op3_btn_led_init(OP3_BTN_LED *b) {
    mem_zero(b, sizeof(*b));
    b->keys_enabled = 1U;

    const volatile ULONG *core = (const volatile ULONG *)OP3_BTN_MAP_IO(
        OP3_SPMI_CORE_PHYS, OP3_SPMI_CORE_SIZE, OP3_SPMI_PAGE_RO_NOCACHE);
    if (!core) {
        OP3_BTN_LOG_DWORD(L"BtnLedInit", 0xEE01U);
        return;
    }
    ULONG arb_ver = OP3_BTN_MMIO_RD(core, OP3_SPMI_CORE_VERSION);
    int32_t found_apid = -1;
    if (arb_ver >= OP3_SPMI_VERSION_V2_MIN) {
        for (ULONG apid = 0; apid < OP3_SPMI_MAX_APIDS; ++apid) {
            ULONG reg_chnl = OP3_BTN_MMIO_RD(core, OP3_SPMI_CORE_REG_CHNL(apid));
            if (((reg_chnl >> 8) & 0xFFFU) == OP3_BTN_LED_PPID) {
                found_apid = (int32_t)apid;
                break;
            }
        }
    }
    OP3_BTN_UNMAP_IO(core, OP3_SPMI_CORE_SIZE);

    if (found_apid < 0) {
        OP3_BTN_LOG_DWORD(L"BtnLedInit", (arb_ver < OP3_SPMI_VERSION_V2_MIN) ? 0xEE02U : 0xEE03U);
        return;
    }

    /* Map only per-APID OBSRVR + CHNLS pages (never SPMI_CNFG 0x0400A000).
     * Any write ownership mismatch is cleanly flagged by OP3_SPMI_STATUS_ERR_MASK. */
    ULONGLONG ch_off = OP3_SPMI_APID_STRIDE * (ULONGLONG)(ULONG)found_apid;
    b->spmi_obsrvr = (volatile ULONG *)OP3_BTN_MAP_IO(
        OP3_SPMI_OBSRVR_PHYS + ch_off, OP3_SPMI_CH_MAP_SIZE, PAGE_READWRITE_NOCACHE);
    b->spmi_chnls = (volatile ULONG *)OP3_BTN_MAP_IO(
        OP3_SPMI_CHNLS_PHYS + ch_off, OP3_SPMI_CH_MAP_SIZE, PAGE_READWRITE_NOCACHE);
    if (!b->spmi_obsrvr || !b->spmi_chnls) {
        if (b->spmi_obsrvr) OP3_BTN_UNMAP_IO(b->spmi_obsrvr, OP3_SPMI_CH_MAP_SIZE);
        if (b->spmi_chnls)  OP3_BTN_UNMAP_IO(b->spmi_chnls, OP3_SPMI_CH_MAP_SIZE);
        b->spmi_obsrvr = 0;
        b->spmi_chnls = 0;
        OP3_BTN_LOG_DWORD(L"BtnLedInit", 0xEE05U);
        return;
    }

    /* Verify PMI8994 peripheral @ 0x2A3 is Q_MPP_TYPE (0x11) with current-sink capability. */
    UCHAR periph_type = 0U, periph_sub = 0U;
    if (op3_btn_spmi_readb(b, OP3_MPP_REG_TYPE, &periph_type) != 0 ||
        op3_btn_spmi_readb(b, OP3_MPP_REG_SUBTYPE, &periph_sub) != 0 ||
        periph_type != OP3_MPP_TYPE_EXPECTED ||
        periph_sub == OP3_MPP_SUBTYPE_4CH_NO_SINK ||
        periph_sub == OP3_MPP_SUBTYPE_ULT_NO_SINK) {
        OP3_BTN_UNMAP_IO(b->spmi_obsrvr, OP3_SPMI_CH_MAP_SIZE);
        OP3_BTN_UNMAP_IO(b->spmi_chnls, OP3_SPMI_CH_MAP_SIZE);
        b->spmi_obsrvr = 0;
        b->spmi_chnls = 0;
        OP3_BTN_LOG_DWORD(L"BtnLedInit", 0xEE200000U | ((ULONG)periph_type << 8) | periph_sub);
        return;
    }

    UCHAR boot40 = 0U, boot41 = 0U, boot46 = 0U, boot4c = 0U;
    (void)op3_btn_spmi_readb(b, OP3_MPP_REG_MODE_CTRL, &boot40);
    (void)op3_btn_spmi_readb(b, OP3_MPP_REG_VIN_CTRL,  &boot41);
    (void)op3_btn_spmi_readb(b, OP3_MPP_REG_EN_CTRL,   &boot46);
    (void)op3_btn_spmi_readb(b, OP3_MPP_REG_SINK_CTRL, &boot4c);
    OP3_BTN_LOG_DWORD(L"BtnLedBootCfg",
        (ULONG)boot40 | ((ULONG)boot41 << 8) | ((ULONG)boot46 << 16) | ((ULONG)boot4c << 24));

    /* Force clean OFF first (matching OnePlus leds-qpnp.c:4084 boot-off fix),
     * then program VIN_CTRL = VIN0 (0x00) and SINK_CTRL = 5 mA (0x00). */
    int rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_MODE_CTRL, OP3_MPP_MODE_MASK, OP3_MPP_MODE_OFF);
    if (rc == 0) rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_EN_CTRL, OP3_MPP_EN_MASK, OP3_MPP_EN_OFF);
    if (rc == 0) rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_VIN_CTRL, OP3_MPP_VIN_MASK, OP3_MPP_VIN_DEFAULT);
    if (rc == 0) rc = op3_btn_spmi_masked_writeb(b, OP3_MPP_REG_SINK_CTRL, OP3_MPP_SINK_MASK, OP3_BTN_LED_SINK_CODE);
    if (rc != 0) {
        OP3_BTN_UNMAP_IO(b->spmi_obsrvr, OP3_SPMI_CH_MAP_SIZE);
        OP3_BTN_UNMAP_IO(b->spmi_chnls, OP3_SPMI_CH_MAP_SIZE);
        b->spmi_obsrvr = 0;
        b->spmi_chnls = 0;
        OP3_BTN_LOG_DWORD(L"BtnLedInit", 0xEE30U | (ULONG)(-rc));
        return;
    }

    b->apid = (USHORT)found_apid;
    b->ok = 1U;
    b->is_on = 0U;
    OP3_BTN_LOG_DWORD(L"BtnLedInit",
        0x80000000U | ((ULONG)b->apid << 16) | ((ULONG)periph_type << 8) | periph_sub);
}

/* Called from IOCTL_HID_SET_FEATURE (Report ID 4) / ACTIVATE / DEACTIVATE.
 * Zero MMIO, safe at any IRQL. */
static inline void op3_btn_led_set_enabled(OP3_BTN_LED *b, BOOLEAN enabled) {
    __atomic_store_n(&b->keys_enabled, enabled ? 1U : 0U, __ATOMIC_RELEASE);
}

/* Called from op3_poll_thread inside op3_process_navigation().
 * Pure RAM updates (~2 ns; 1 byte compare when steady), ZERO MMIO, ZERO locks! */
static inline void op3_btn_led_notify_nav(OP3_BTN_LED *b, UCHAR active_nav_mask, ULONGLONG now_100ns) {
    if (!b->ok) return;
    if (active_nav_mask != b->prev_nav_mask) {
        ULONG s = b->activity_seq + 1U;
        __atomic_store_n(&b->activity_seq, s, __ATOMIC_RELEASE);
        __atomic_store_n(&b->ev_ts_lo, (ULONG)(now_100ns & 0xFFFFFFFFULL), __ATOMIC_RELAXED);
        __atomic_store_n(&b->ev_ts_hi, (ULONG)(now_100ns >> 32), __ATOMIC_RELAXED);
        __atomic_store_n(&b->nav_held, (active_nav_mask != 0U) ? 1U : 0U, __ATOMIC_RELAXED);
        __atomic_store_n(&b->activity_seq, s + 1U, __ATOMIC_RELEASE);
        b->prev_nav_mask = active_nav_mask;
    }
}

/* Called every ~8 ms from op3_fpc_thread on CPU0 at PASSIVE_LEVEL.
 * Performs SPMI MMIO writes ONLY when transitioning OFF->ON or ON->OFF. */
static void op3_btn_led_tick(OP3_BTN_LED *b, ULONGLONG now_100ns, BOOLEAN fpc_phys_held) {
    if (!b->ok) return;

    ULONG enabled = __atomic_load_n(&b->keys_enabled, __ATOMIC_ACQUIRE);
    ULONG seq = 0U, lo = 0U, hi = 0U, nav_h = 0U;
    for (ULONG tries = 0U; tries < 4U; ++tries) {
        ULONG s1 = __atomic_load_n(&b->activity_seq, __ATOMIC_ACQUIRE);
        lo    = __atomic_load_n(&b->ev_ts_lo, __ATOMIC_RELAXED);
        hi    = __atomic_load_n(&b->ev_ts_hi, __ATOMIC_RELAXED);
        nav_h = __atomic_load_n(&b->nav_held, __ATOMIC_RELAXED);
        ULONG s2 = __atomic_load_n(&b->activity_seq, __ATOMIC_ACQUIRE);
        if (s1 == s2 && (s1 & 1U) == 0U) {
            seq = s1;
            break;
        }
        seq = s2 & ~1U;
    }
    ULONG held = nav_h | (fpc_phys_held ? 1U : 0U);

    if (!enabled) {
        b->seen_seq = seq;
        b->off_deadline_100ns = 0ULL;
    } else {
        if (seq != b->seen_seq) {
            b->seen_seq = seq;
            b->err_streak = 0U;
            ULONGLONG ev_ts = ((ULONGLONG)hi << 32) | (ULONGLONG)lo;
            if (ev_ts == 0ULL || ev_ts > now_100ns) ev_ts = now_100ns;
            ULONGLONG base_ts = (held != 0U) ? now_100ns : ev_ts;
            ULONGLONG dl = base_ts + OP3_BTN_LED_TIMEOUT_100NS;
            b->off_deadline_100ns = (dl != 0ULL) ? dl : 1ULL;
        }
        if (held != 0U) {
            ULONGLONG dl = now_100ns + OP3_BTN_LED_TIMEOUT_100NS;
            b->off_deadline_100ns = (dl != 0ULL) ? dl : 1ULL;
        }
        if (b->off_deadline_100ns != 0ULL && now_100ns >= b->off_deadline_100ns) {
            b->off_deadline_100ns = 0ULL;
        }
    }

    BOOLEAN want_on = (b->off_deadline_100ns != 0ULL) ? 1U : 0U;
    if (want_on != b->is_on && b->err_streak < OP3_BTN_LED_MAX_ERR_STREAK) {
        if (op3_btn_led_hw_set(b, want_on) == 0) {
            b->is_on = want_on;
            b->err_streak = 0U;
            if (want_on) b->on_count++;
            else         b->off_count++;
        } else {
            b->err_streak++;
            b->err_count++;
        }
    }
}

/* Instant trigger from op3_poll_fpc() (already on op3_fpc_thread!) right before
 * its 300 ms Home debounce sleep so touching FPC1020 Home lights LEDs at 0 ms. */
static inline void op3_btn_led_pulse_fpc(OP3_BTN_LED *b, ULONGLONG now_100ns) {
    if (!b->ok) return;
    b->err_streak = 0U;
    op3_btn_led_tick(b, now_100ns, 1U);
}

/* Called during op3_stop_hw() (IRP_MN_STOP_DEVICE / REMOVE_DEVICE / SURPRISE_REMOVAL)
 * AFTER op3_poll_thread and op3_fpc_thread have both terminated. Guarantees clean OFF. */
static void op3_btn_led_stop(OP3_BTN_LED *b) {
    if (b->ok) {
        (void)op3_btn_led_hw_set(b, 0U);
        b->is_on = 0U;
        b->ok = 0U;
    }
    if (b->spmi_obsrvr) {
        OP3_BTN_UNMAP_IO(b->spmi_obsrvr, OP3_SPMI_CH_MAP_SIZE);
        b->spmi_obsrvr = 0;
    }
    if (b->spmi_chnls) {
        OP3_BTN_UNMAP_IO(b->spmi_chnls, OP3_SPMI_CH_MAP_SIZE);
        b->spmi_chnls = 0;
    }
    b->off_deadline_100ns = 0ULL;
}

#endif /* OP3_BTN_BACKLIGHT_INC_C */
