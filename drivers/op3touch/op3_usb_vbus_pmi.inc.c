/*
 * op3_usb_vbus_pmi.inc.c — OnePlus 3 (MSM8996 / PMI8994) Dynamic USBIN VBUS
 * Gating Helper for op3touch.sys (32-bit Windows 10 Mobile WDM).
 *
 * Root cause & hardware proofs:
 *  1. Why §7.113 needed a VBUS override (QcUsbFnSsFilter8996.sys ImageBase 0x400000):
 *     - Run 108 SYSTEM.replayed Enum\ACPI\QCOM2484\2&daba3ff&0 binds ufxsynopsys
 *       with LowerFilters = QcUsbFnSSFilter (loaded at t = 5.734 s in Run 101).
 *     - QcUsbFnSsFilter!PrepareHardware (0x40e6c0) initializes ctx->IsSuspended
 *       (ctx + 0x24) = 0.
 *     - QcUsbFnSsFilter!EvtDeviceD0Entry (0x4072c8..0x407446) checks
 *       if (*(uint8_t*)(ctx + 0x24) == 0) return STATUS_SUCCESS (0x4072d8..0x4072e0),
 *       skipping SetVbusValid (0x405c04) on cold boot! Only resume from D3
 *       (after EvtDeviceD0Exit @ 0x40702a calls ClearVbusValid @ 0x405c5c and
 *       sets ctx + 0x24 = 1 @ 0x40704a) invokes SetVbusValid (0x4073cc).
 *     - OP3 aboot leaves QSCRATCH HS_PHY_CTRL (0x06AF8810) = 0x10000000
 *       (SW_SESSVLD_SEL=1, UTMI_OTG_VBUS_VALID=0), and OP3 has no hardware VBUS
 *       sense wired into the HS PHY.
 *
 *  2. Why dynamic PMI8994 USBIN polling is safe & accurate:
 *     - OP3 DTB (op3_dtb00.dts L6244-6257, L7327-7331): PMI8994 on SPMI SID 2,
 *       qcom,usb-chgpth@1300 (PID = 0x13 -> PPID = 0x0213).
 *     - Linux drivers/power/qpnp-smbcharger.c (L832-969):
 *         +0x10 INT_RT_STS:
 *           BIT(0) = 0x01 USBIN_UV_BIT (under-voltage)
 *           BIT(1) = 0x02 USBIN_OV_BIT (over-voltage)
 *           BIT(2) = 0x04 USBIN_SRC_DET_BIT (USB source detected)
 *         +0x0D USBCHGPTH_INPUT_STS:
 *           BIT(5) = 0x20 USBIN_9V
 *           BIT(4) = 0x10 USBIN_UNREG
 *           BIT(3) = 0x08 USBIN_LV
 *       USBIN VBUS is valid iff (exactly Linux is_usb_present(), qpnp-smbcharger.c):
 *           (rt_sts & (SRC_DET|OV)) == SRC_DET  &&  (input_sts & 0x38) != 0
 *       USBIN_UV is deliberately ignored, as in Linux, so a transient UV flag on the
 *       immediate boot sample can never drop a plugged cable's VBUS-valid.
 *     - Read-only MSM8996 SPMI PMIC Arbiter v2 Observer:
 *         CORE   = 0x0400F000 (4 KB, RO uncached): VERSION @ +0x000 >= 0x20010000,
 *                  REG_CHNL(apid) @ +0x800 + 4*apid -> ((val >> 8) & 0xFFF) == PPID.
 *         OBSRVR = 0x04C00000 + 0x8000*apid (4 KB, EE 0 read-only observer channel).
 *       This helper NEVER maps SPMI CHNLS (0x04400000) and NEVER issues SPMI
 *       writes. No Windows driver owns PPID 0x0213 (PMBT/QCOM2453 is absent).
 *
 *  3. High-Speed QSCRATCH gating & GCC power-domain safety:
 *     - OP3 DTB (op3_dtb00.dts L6154): maximum-speed = "high-speed" -> touch ONLY
 *       QSCRATCH HS_PHY_CTRL (0x06AF8810), never SS_PHY_CTRL (0x06AF8830).
 *     - Guard EVERY 0x06AF8810 access with GCC_USB30_GDSCR (0x0030F004, BIT(31)
 *       PWR_ON == 1) AND GCC_USB30_MASTER_CBCR (0x0030F008, BIT(31) CLK_OFF == 0);
 *       otherwise touching QSCRATCH bus-faults / resets the SoC.
 *     - Plug   : HS_PHY_CTRL = (v | BIT(28) | BIT(20)) + dsb sy + readback.
 *     - Unplug : HS_PHY_CTRL = (v | BIT(28)) & ~BIT(20) + dsb sy + readback
 *       (SW_SESSVLD_SEL BIT(28) stays 1 so the PHY sees software VBUS=0 cleanly).
 *
 *  4. Replug & S0-idle companion note:
 *     - On boot with cable plugged in, op3_usb_vbus_pmi_init() takes an immediate
 *       1-sample reading (~t = 3.7 s, ~2 s BEFORE UFN0 starts at t = 5.7 s) so
 *       UTMI_OTG_VBUS_VALID is asserted before ufxsynopsys.sys enters S0-idle.
 *     - For unplugged-boot -> plug AND plug -> unplug -> replug, pair this helper
 *       with op3_usbfn_nos0idle.asli (UFN0 _S0W = 0) so ufxsynopsys.sys does not
 *       mask GIC SPI 163 (0xA3) while idling without CAD/PMBT notifications.
 *
 *  5. Threading & zero-spam rules:
 *     - Runs exclusively at PASSIVE_LEVEL on CPU0 (init in IRP_MN_START_DEVICE,
 *       tick every ~256 ms in op3_fpc_thread, stop in op3_stop_hw after thread join).
 *     - Zero runtime ZwFlushKey / registry writes on steady-state polls; logs
 *       only on init, state transitions, and hardware-heal edges.
 *     - Zero new PE imports; zero macro collisions with op3_btn_backlight.inc.c.
 */

#ifndef OP3_USB_VBUS_PMI_INC_C
#define OP3_USB_VBUS_PMI_INC_C

/* ---- MSM8996 GCC USB30 + QSCRATCH constants ---- */
#define OP3_VBUS_GCC_PHYS                 0x0030F000ULL
#define OP3_VBUS_GCC_SIZE                 0x00001000U
#define OP3_VBUS_GCC_GDSCR_OFF            0x004U   /* BIT(31) = PWR_ON */
#define OP3_VBUS_GCC_MASTER_CBCR_OFF      0x008U   /* BIT(31) = CLK_OFF */

#define OP3_VBUS_QSCRATCH_PHYS            0x06AF8000ULL
#define OP3_VBUS_QSCRATCH_SIZE            0x00001000U
#define OP3_VBUS_HS_PHY_CTRL_OFF          0x810U
#define OP3_VBUS_BIT_UTMI_OTG_VBUS_VALID  (1U << 20)
#define OP3_VBUS_BIT_SW_SESSVLD_SEL       (1U << 28)

/* ---- MSM8996 SPMI PMIC Arbiter v2 read-only Observer constants ---- */
#define OP3_VBUS_SPMI_CORE_PHYS           0x0400F000ULL
#define OP3_VBUS_SPMI_CORE_SIZE           0x00001000U
#define OP3_VBUS_SPMI_OBSRVR_PHYS         0x04C00000ULL
#define OP3_VBUS_SPMI_APID_STRIDE         0x00008000ULL
#define OP3_VBUS_SPMI_CH_MAP_SIZE         0x00001000U
#define OP3_VBUS_PAGE_RO_NOCACHE          0x00000202U /* PAGE_READONLY | PAGE_NOCACHE */
#define OP3_VBUS_PAGE_RW_NOCACHE          0x00000204U /* PAGE_READWRITE | PAGE_NOCACHE */

#define OP3_VBUS_SPMI_CORE_VERSION        0x000U
#define OP3_VBUS_SPMI_VERSION_V2_MIN      0x20010000U
#define OP3_VBUS_SPMI_REG_CHNL(apid)      (0x800U + 4U * (apid))
#define OP3_VBUS_SPMI_MAX_APIDS           512U

#define OP3_VBUS_SPMI_CH_CMD              0x00U
#define OP3_VBUS_SPMI_CH_STATUS           0x08U
#define OP3_VBUS_SPMI_CH_RDATA0           0x18U

#define OP3_VBUS_SPMI_OP_EXT_READL        1U
#define OP3_VBUS_SPMI_STATUS_DONE         (1U << 0)
#define OP3_VBUS_SPMI_STATUS_ERR_MASK     0x0EU /* FAILURE(2) | DENIED(4) | DROPPED(8) */
#define OP3_VBUS_SPMI_POLL_MAX_US         100U

/* ---- PMI8994 usb-chgpth@1300 (SID 2, PID 0x13 -> PPID 0x0213) ---- */
#define OP3_VBUS_PMI_SID                  2U
#define OP3_VBUS_PMI_PID                  0x13U
#define OP3_VBUS_PMI_PPID                 ((OP3_VBUS_PMI_SID << 8) | OP3_VBUS_PMI_PID)

#define OP3_VBUS_REG_PERPH_TYPE           0x04U
#define OP3_VBUS_REG_PERPH_SUBTYPE        0x05U
#define OP3_VBUS_REG_INPUT_STS            0x0DU
#define OP3_VBUS_REG_INT_RT_STS           0x10U

#define OP3_VBUS_RT_USBIN_UV              0x01U
#define OP3_VBUS_RT_USBIN_OV              0x02U
#define OP3_VBUS_RT_USBIN_SRC_DET         0x04U
#define OP3_VBUS_RT_VALID_MASK            (OP3_VBUS_RT_USBIN_UV | OP3_VBUS_RT_USBIN_OV | OP3_VBUS_RT_USBIN_SRC_DET)
#define OP3_VBUS_RT_PRESENT_MASK          (OP3_VBUS_RT_USBIN_OV | OP3_VBUS_RT_USBIN_SRC_DET) /* Linux is_usb_present() */

#define OP3_VBUS_IN_USBIN_LV              0x08U
#define OP3_VBUS_IN_USBIN_UNREG           0x10U
#define OP3_VBUS_IN_USBIN_9V              0x20U
#define OP3_VBUS_IN_VALID_MASK            (OP3_VBUS_IN_USBIN_LV | OP3_VBUS_IN_USBIN_UNREG | OP3_VBUS_IN_USBIN_9V)

/* 2 agreeing ticks at 256 ms (~0.25-0.5 s debounce) on runtime edges */
#ifndef OP3_VBUS_DEBOUNCE_SAMPLES
#define OP3_VBUS_DEBOUNCE_SAMPLES         2U
#endif
#define OP3_VBUS_MAX_ERR_LOG_STREAK       4U

/* ---- Native ACPI USBN(0/1) notification via \_SB.TCHP PDO (IOCTL_ACPI_EVAL_METHOD) ----
 * Binary-verified against retail W10M acpi.sys (0x1b87c/0x1ca94/0x1cc20),
 * ufxsynopsys.sys (0x25434/0x25574/0x14a7c/0x14c84), and QcUsbFnSsFilter8996.sys (0x40554c):
 *   - IOCTL_ACPI_EVAL_METHOD = CTL_CODE(FILE_DEVICE_ACPI=0x32, 1, METHOD_BUFFERED=0, RW=3) = 0x0032C004
 *   - ACPI_EVAL_INPUT_BUFFER_SIMPLE_INTEGER_SIGNATURE = 'IieA' = 0x49696541 ("AeiI")
 *   - acpi.sys!0x1cacc requires OutputBufferLength >= 0x14 (20 B, sizeof(ACPI_EVAL_OUTPUT_BUFFER)).
 */
#define OP3_VBUS_IOCTL_ACPI_EVAL_METHOD   0x0032C004U
#define OP3_VBUS_ACPI_IN_INT_SIG          0x49696541U /* "AeiI" */
#define OP3_VBUS_ACPI_METHOD_USBN         0x4E425355U /* "USBN" */
#define OP3_VBUS_ACPI_OUT_BUF_BYTES       32U

typedef struct {
    ULONG Signature;         /* +0x00 = 0x49696541 ("AeiI") */
    ULONG MethodNameAsUlong; /* +0x04 = 0x4E425355 ("USBN") */
    ULONG IntegerArgument;   /* +0x08 = 0 (Detach 0x81) or 1 (Attach 0x80) */
} OP3_VBUS_ACPI_IN_INT;

_Static_assert(sizeof(OP3_VBUS_ACPI_IN_INT) == 12U, "ACPI_EVAL_INPUT_BUFFER_SIMPLE_INTEGER must be 12 bytes");
_Static_assert(__builtin_offsetof(OP3_VBUS_ACPI_IN_INT, Signature) == 0U, "Signature must be +0x00");
_Static_assert(__builtin_offsetof(OP3_VBUS_ACPI_IN_INT, MethodNameAsUlong) == 4U, "MethodNameAsUlong must be +0x04");
_Static_assert(__builtin_offsetof(OP3_VBUS_ACPI_IN_INT, IntegerArgument) == 8U, "IntegerArgument must be +0x08");
_Static_assert(OP3_VBUS_IOCTL_ACPI_EVAL_METHOD == 0x0032C004U, "IOCTL_ACPI_EVAL_METHOD must be 0x0032C004");
_Static_assert(OP3_VBUS_ACPI_IN_INT_SIG == 0x49696541U, "SIMPLE_INTEGER signature must be AeiI");
_Static_assert(OP3_VBUS_ACPI_METHOD_USBN == 0x4E425355U, "Method name must be USBN");
_Static_assert(OP3_VBUS_ACPI_OUT_BUF_BYTES >= 0x14U, "OutputBufferLength must be >= 0x14 for acpi.sys");

_Static_assert(OP3_VBUS_PMI_PPID == 0x0213U, "PMI8994 usb-chgpth PPID must be 0x0213");
_Static_assert(OP3_VBUS_RT_VALID_MASK == 0x07U, "USBIN RT_STS mask must cover UV|OV|SRC_DET");
_Static_assert(OP3_VBUS_RT_PRESENT_MASK == 0x06U, "USBIN present test must use OV|SRC_DET only (UV ignored, as Linux)");
_Static_assert(OP3_VBUS_IN_VALID_MASK == 0x38U, "USBIN INPUT_STS mask must cover LV|UNREG|9V");
_Static_assert(OP3_VBUS_BIT_UTMI_OTG_VBUS_VALID == 0x00100000U, "UTMI_OTG_VBUS_VALID must be BIT(20)");
_Static_assert(OP3_VBUS_BIT_SW_SESSVLD_SEL == 0x10000000U, "SW_SESSVLD_SEL must be BIT(28)");
_Static_assert(OP3_VBUS_SPMI_REG_CHNL(511U) == 0xFFCU, "512 APIDs must fit in 4 KB CORE page");

/* ---- Overridable hooks for host unit testing (zero overhead on ARM32 WDM) ---- */
#if defined(__arm__) || defined(__thumb__)
#define OP3_VBUS_DSB() __asm__ volatile("dsb sy" ::: "memory")
#else
#define OP3_VBUS_DSB() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#endif

#ifndef OP3_VBUS_MAP_IO
#define OP3_VBUS_MAP_IO(phys, sz, prot)   MmMapIoSpaceEx((phys), (sz), (prot))
#define OP3_VBUS_UNMAP_IO(ptr, sz)        MmUnmapIoSpace((PVOID)(ptr), (sz))
#endif

#ifndef OP3_VBUS_STALL_US
#define OP3_VBUS_STALL_US(us)             KeStallExecutionProcessor((us))
#endif

#ifndef OP3_VBUS_LOG_DWORD
#define OP3_VBUS_LOG_DWORD(name, val)     reg_log_dword((name), (val))
#endif

#ifndef OP3_VBUS_ACPI_DEV_T
#define OP3_VBUS_ACPI_DEV_T               DEVICE_OBJECT
#endif

#ifndef OP3_VBUS_MMIO_RD
static inline ULONG op3_vbus_mmio_rd(const volatile ULONG *base, ULONG off) {
    return base[off >> 2];
}
static inline void op3_vbus_mmio_wr(volatile ULONG *base, ULONG off, ULONG val) {
    base[off >> 2] = val;
    OP3_VBUS_DSB();
}
#define OP3_VBUS_MMIO_RD(base, off)       op3_vbus_mmio_rd((base), (off))
#define OP3_VBUS_MMIO_WR(base, off, val)  op3_vbus_mmio_wr((base), (off), (val))
#endif

typedef struct {
    const volatile ULONG *gcc;            /* 0x0030F000 (4 KB RO uncached) */
    volatile ULONG       *qs;             /* 0x06AF8000 (4 KB RW uncached) */
    volatile ULONG       *spmi_obsrvr;    /* 0x04C00000 + 0x8000*apid (4 KB Observer) */
    OP3_VBUS_ACPI_DEV_T  *acpi_dev;       /* \_SB.TCHP lower device object for IOCTL_ACPI_EVAL_METHOD */

    USHORT                apid;           /* discovered APID for PPID 0x0213 */
    UCHAR                 inited;         /* 1 once init() has run */
    UCHAR                 pmi_ok;         /* 1 when PMI8994 Observer channel is active */
    UCHAR                 fallback_force; /* 1 when PPID discovery failed -> §7.113 fallback */
    UCHAR                 init_sampled;   /* 1 after first valid PMI sample committed */
    UCHAR                 stable_vbus;    /* debounced logical VBUS state (0 or 1) */
    UCHAR                 pending_vbus;   /* candidate state awaiting debounce */
    UCHAR                 pending_count;  /* consecutive samples matching pending_vbus */
    UCHAR                 last_rt_sts;    /* last read +0x10 INT_RT_STS */
    UCHAR                 last_in_sts;    /* last read +0x0D INPUT_STS */
    UCHAR                 err_streak;     /* consecutive SPMI read failures */
    UCHAR                 fallback_notified; /* 1 once fallback mode emitted USBN(1) */

    ULONG                 set_count;      /* times HS_PHY_CTRL BIT(20) was asserted */
    ULONG                 clear_count;    /* times HS_PHY_CTRL BIT(20) was cleared */
    ULONG                 transitions;    /* debounced logical 0<->1 edges */
    ULONG                 skipped_off;    /* QSCRATCH syncs skipped due to GDSC/CLK off */
    ULONG                 spmi_errors;    /* total SPMI Observer read failures */
    ULONG                 notify_ok;      /* successful \_SB.TCHP.USBN() evaluations */
    ULONG                 notify_err;     /* failed \_SB.TCHP.USBN() evaluations */
    ULONG                 last_notify_status; /* last NTSTATUS from USBN() */
} OP3_USB_VBUS_CTX;

#ifndef OP3_VBUS_NOTIFY_ACPI
static __attribute__((noinline)) NTSTATUS op3_vbus_eval_acpi_usbn(OP3_VBUS_ACPI_DEV_T *acpi_dev, UCHAR vbus_present) {
    if (!acpi_dev) return STATUS_DEVICE_NOT_CONNECTED;
    OP3_VBUS_ACPI_IN_INT in;
    UCHAR out_buf[OP3_VBUS_ACPI_OUT_BUF_BYTES];
    in.Signature = OP3_VBUS_ACPI_IN_INT_SIG;
    in.MethodNameAsUlong = OP3_VBUS_ACPI_METHOD_USBN;
    in.IntegerArgument = vbus_present ? 1U : 0U;
    for (ULONG i = 0; i < (ULONG)sizeof(out_buf); ++i) out_buf[i] = 0U;

    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    KeInitializeEvent(&ev, 0 /* NotificationEvent */, 0);
    iosb.Status = STATUS_SUCCESS;
    iosb.Information = 0;

    IRP *irp = IoBuildDeviceIoControlRequest(
        OP3_VBUS_IOCTL_ACPI_EVAL_METHOD, acpi_dev,
        &in, (ULONG)sizeof(in),
        out_buf, (ULONG)sizeof(out_buf),
        0U /* IRP_MJ_DEVICE_CONTROL */,
        &ev, &iosb);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;

    NTSTATUS st = IofCallDriver(acpi_dev, irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, 0, 0, 0, 0);
        st = iosb.Status;
    }
    return st;
}
#define OP3_VBUS_NOTIFY_ACPI(u, v)        op3_vbus_eval_acpi_usbn((u)->acpi_dev, (v))
#endif

/* Deliver native ACPI Attach (0x80) / Detach (0x81) to \_SB.URS0.UFN0 via \_SB.TCHP.USBN.
 * Called strictly at PASSIVE_LEVEL ONLY on boot init and debounced edges (zero steady-state spam).
 * Non-fatal on legacy DSDTs without Method(USBN) (acpi.sys returns STATUS_OBJECT_NAME_NOT_FOUND). */
static __attribute__((noinline)) void op3_vbus_notify_acpi(OP3_USB_VBUS_CTX *u, UCHAR vbus_present) {
    if (!u || !u->acpi_dev) return;
    NTSTATUS st = OP3_VBUS_NOTIFY_ACPI(u, vbus_present);
    u->last_notify_status = (ULONG)st;
    if (NT_SUCCESS(st)) {
        u->notify_ok++;
        OP3_VBUS_LOG_DWORD(L"UsbVbusNotifyOk", u->notify_ok);
    } else {
        u->notify_err++;
        OP3_VBUS_LOG_DWORD(L"UsbVbusNotifyErr", u->notify_err);
    }
    OP3_VBUS_LOG_DWORD(L"UsbVbusLastNotifySt", u->last_notify_status);
}

static int op3_vbus_spmi_readb(OP3_USB_VBUS_CTX *u, UCHAR reg, UCHAR *out) {
    volatile ULONG *obs = u->spmi_obsrvr;
    if (!obs) return -1;
    ULONG cmd = (OP3_VBUS_SPMI_OP_EXT_READL << 27) | (((ULONG)reg & 0xFFU) << 4) | 0U;
    OP3_VBUS_MMIO_WR(obs, OP3_VBUS_SPMI_CH_CMD, cmd);
    /* 1 us initial stall crosses the 19.2 MHz SPMI clock domain (qcspmi8996 @ 0x402276)
     * so a stale pre-command DONE=1 bit is never sampled. */
    for (ULONG i = 0; i < OP3_VBUS_SPMI_POLL_MAX_US; ++i) {
        OP3_VBUS_STALL_US(1U);
        ULONG st = OP3_VBUS_MMIO_RD(obs, OP3_VBUS_SPMI_CH_STATUS);
        if (st == 0U) continue;
        if ((st & OP3_VBUS_SPMI_STATUS_ERR_MASK) != 0U ||
            (st & OP3_VBUS_SPMI_STATUS_DONE) == 0U) {
            return -2;
        }
        *out = (UCHAR)(OP3_VBUS_MMIO_RD(obs, OP3_VBUS_SPMI_CH_RDATA0) & 0xFFU);
        return 0;
    }
    return -3;
}

static inline BOOLEAN op3_vbus_decode_usbin_valid(UCHAR rt_sts, UCHAR in_sts) {
    return (BOOLEAN)(((rt_sts & OP3_VBUS_RT_PRESENT_MASK) == OP3_VBUS_RT_USBIN_SRC_DET) &&
                     ((in_sts & OP3_VBUS_IN_VALID_MASK) != 0U));
}

static inline BOOLEAN op3_vbus_usb30_powered(const OP3_USB_VBUS_CTX *u) {
    if (!u->gcc || !u->qs) return 0U;
    ULONG gdscr = OP3_VBUS_MMIO_RD(u->gcc, OP3_VBUS_GCC_GDSCR_OFF);
    ULONG cbcr  = OP3_VBUS_MMIO_RD(u->gcc, OP3_VBUS_GCC_MASTER_CBCR_OFF);
    /* GDSCR.PWR_ON (bit 31) MUST be 1 and MASTER_CBCR.CLK_OFF (bit 31) MUST be 0,
     * otherwise reading/writing QSCRATCH (0x06AF8810) resets the SoC. */
    return (BOOLEAN)(((gdscr & 0x80000000U) != 0U) && ((cbcr & 0x80000000U) == 0U));
}

/* Synchronize QSCRATCH HS_PHY_CTRL (0x06AF8810) to desired_vbus (0 or 1).
 * Returns 1 if HS_PHY_CTRL was modified, 0 if unchanged or USB30 block is off. */
static BOOLEAN op3_vbus_apply_qscratch(OP3_USB_VBUS_CTX *u, UCHAR desired_vbus) {
    if (!op3_vbus_usb30_powered(u)) {
        u->skipped_off++;
        return 0U;
    }
    ULONG cur = OP3_VBUS_MMIO_RD(u->qs, OP3_VBUS_HS_PHY_CTRL_OFF);
    ULONG want;
    if (desired_vbus) {
        want = cur | OP3_VBUS_BIT_SW_SESSVLD_SEL | OP3_VBUS_BIT_UTMI_OTG_VBUS_VALID;
    } else {
        /* Keep SW_SESSVLD_SEL=1 so the HS PHY obeys UTMI_OTG_VBUS_VALID=0 cleanly
         * instead of reading OP3's floating/unwired hardware VBUS comparator. */
        want = (cur | OP3_VBUS_BIT_SW_SESSVLD_SEL) & ~OP3_VBUS_BIT_UTMI_OTG_VBUS_VALID;
    }
    if (want == cur) return 0U;

    OP3_VBUS_MMIO_WR(u->qs, OP3_VBUS_HS_PHY_CTRL_OFF, want);
    /* Posted-write readback matching dwc3_msm_write_readback() (dwc3-msm.c L3809). */
    (void)OP3_VBUS_MMIO_RD(u->qs, OP3_VBUS_HS_PHY_CTRL_OFF);

    if (desired_vbus) {
        u->set_count++;
        OP3_VBUS_LOG_DWORD(L"UsbVbusSet", u->set_count);
    } else {
        u->clear_count++;
        OP3_VBUS_LOG_DWORD(L"UsbVbusCleared", u->clear_count);
    }
    return 1U;
}

/* Poll once at ~4 Hz (256 ms) from op3_fpc_thread at PASSIVE_LEVEL on CPU0. */
static __attribute__((noinline)) void op3_usb_vbus_pmi_tick(OP3_USB_VBUS_CTX *u) {
    if (!u || !u->inited) return;

    if (u->fallback_force) {
        (void)op3_vbus_apply_qscratch(u, 1U);
        if (!u->fallback_notified) {
            u->fallback_notified = 1U;
            op3_vbus_notify_acpi(u, 1U);
        }
        return;
    }
    if (!u->pmi_ok) return;

    UCHAR rt = 0U, in_sts = 0U;
    int rc_rt = op3_vbus_spmi_readb(u, OP3_VBUS_REG_INT_RT_STS, &rt);
    int rc_in = (rc_rt == 0) ? op3_vbus_spmi_readb(u, OP3_VBUS_REG_INPUT_STS, &in_sts) : rc_rt;
    if (rc_rt != 0 || rc_in != 0) {
        u->spmi_errors++;
        if (u->err_streak < 255U) u->err_streak++;
        if (u->err_streak == OP3_VBUS_MAX_ERR_LOG_STREAK) {
            OP3_VBUS_LOG_DWORD(L"UsbVbusSpmiErr", u->spmi_errors);
        }
        /* Fail-safe: hold the last known-good debounced VBUS state on bus error.
         * Never poke USB3 QSCRATCH when stable_vbus==0 (unplugged / battery idle). */
        if (u->init_sampled && u->stable_vbus != 0U) {
            (void)op3_vbus_apply_qscratch(u, u->stable_vbus);
        }
        return;
    }
    u->err_streak = 0U;
    u->last_rt_sts = rt;
    u->last_in_sts = in_sts;

    UCHAR raw_vbus = op3_vbus_decode_usbin_valid(rt, in_sts) ? 1U : 0U;

    if (!u->init_sampled) {
        /* Immediate first-sample commit at boot so cable-attached boots assert
         * UTMI_OTG_VBUS_VALID before UFN0/ufxsynopsys starts (~t = 5.7 s). */
        u->init_sampled = 1U;
        u->stable_vbus = raw_vbus;
        u->pending_vbus = raw_vbus;
        u->pending_count = 0U;
        OP3_VBUS_LOG_DWORD(L"UsbVbusPmiState", (ULONG)u->stable_vbus);
        OP3_VBUS_LOG_DWORD(L"UsbVbusLastRt", (ULONG)rt);
        OP3_VBUS_LOG_DWORD(L"UsbVbusLastIn", (ULONG)in_sts);
        (void)op3_vbus_apply_qscratch(u, u->stable_vbus);
        op3_vbus_notify_acpi(u, u->stable_vbus);
        return;
    }

    if (raw_vbus == u->stable_vbus) {
        u->pending_vbus = raw_vbus;
        u->pending_count = 0U;
        /* Keep QSCRATCH healed ONLY while plugged (stable_vbus!=0); never touch USB3
         * QSCRATCH MMIO while unplugged on battery so USB3 AXI/PHY can sleep safely! */
        if (u->stable_vbus != 0U) {
            (void)op3_vbus_apply_qscratch(u, u->stable_vbus);
        }
        return;
    }

    if (raw_vbus == u->pending_vbus) {
        if (u->pending_count < 255U) u->pending_count++;
    } else {
        u->pending_vbus = raw_vbus;
        u->pending_count = 1U;
    }

    if (u->pending_count >= OP3_VBUS_DEBOUNCE_SAMPLES) {
        u->stable_vbus = raw_vbus;
        u->pending_count = 0U;
        u->transitions++;
        OP3_VBUS_LOG_DWORD(L"UsbVbusPmiState", (ULONG)u->stable_vbus);
        OP3_VBUS_LOG_DWORD(L"UsbVbusTransitions", u->transitions);
        OP3_VBUS_LOG_DWORD(L"UsbVbusLastRt", (ULONG)rt);
        OP3_VBUS_LOG_DWORD(L"UsbVbusLastIn", (ULONG)in_sts);
        (void)op3_vbus_apply_qscratch(u, u->stable_vbus);
        /* Unconditional even when GDSC is off (replug from D3): USBN(1) -> Notify(0x80)
         * is what wakes UFN0 D3->D0 and powers VDD_USB_30 back on! */
        op3_vbus_notify_acpi(u, u->stable_vbus);
    }
}

/* Unmap every MMIO window this helper owns (safe on partially initialized ctx). */
static __attribute__((noinline)) void op3_vbus_unmap_all(OP3_USB_VBUS_CTX *u) {
    if (u->spmi_obsrvr) {
        OP3_VBUS_UNMAP_IO(u->spmi_obsrvr, OP3_VBUS_SPMI_CH_MAP_SIZE);
        u->spmi_obsrvr = 0;
    }
    if (u->qs) {
        OP3_VBUS_UNMAP_IO(u->qs, OP3_VBUS_QSCRATCH_SIZE);
        u->qs = 0;
    }
    if (u->gcc) {
        OP3_VBUS_UNMAP_IO(u->gcc, OP3_VBUS_GCC_SIZE);
        u->gcc = 0;
    }
}

/* Called once during IRP_MN_START_DEVICE at PASSIVE_LEVEL. */
static __attribute__((noinline)) void op3_usb_vbus_pmi_init(OP3_USB_VBUS_CTX *u, OP3_VBUS_ACPI_DEV_T *acpi_dev) {
    if (!u) return;
    UCHAR *p = (UCHAR *)u;
    for (ULONG i = 0; i < (ULONG)sizeof(*u); ++i) p[i] = 0U;
    u->acpi_dev = acpi_dev;

    u->gcc = (const volatile ULONG *)OP3_VBUS_MAP_IO(
        OP3_VBUS_GCC_PHYS, OP3_VBUS_GCC_SIZE, OP3_VBUS_PAGE_RO_NOCACHE);
    u->qs = (volatile ULONG *)OP3_VBUS_MAP_IO(
        OP3_VBUS_QSCRATCH_PHYS, OP3_VBUS_QSCRATCH_SIZE, OP3_VBUS_PAGE_RW_NOCACHE);
    if (!u->gcc || !u->qs) {
        OP3_VBUS_LOG_DWORD(L"UsbVbusPmiChan", 0xEEEE0001U);
        op3_vbus_notify_acpi(u, 1U);
        op3_vbus_unmap_all(u);
        u->acpi_dev = 0;
        return;
    }
    u->inited = 1U;

    /* Discover PMI8994 usb-chgpth@1300 (PPID 0x0213) APID via PMIC_ARB_CORE. */
    const volatile ULONG *core = (const volatile ULONG *)OP3_VBUS_MAP_IO(
        OP3_VBUS_SPMI_CORE_PHYS, OP3_VBUS_SPMI_CORE_SIZE, OP3_VBUS_PAGE_RO_NOCACHE);
    int32_t found_apid = -1;
    ULONG arb_ver = 0U;
    if (core) {
        arb_ver = OP3_VBUS_MMIO_RD(core, OP3_VBUS_SPMI_CORE_VERSION);
        if (arb_ver >= OP3_VBUS_SPMI_VERSION_V2_MIN) {
            for (ULONG apid = 0; apid < OP3_VBUS_SPMI_MAX_APIDS; ++apid) {
                ULONG reg_chnl = OP3_VBUS_MMIO_RD(core, OP3_VBUS_SPMI_REG_CHNL(apid));
                if (((reg_chnl >> 8) & 0xFFFU) == OP3_VBUS_PMI_PPID) {
                    found_apid = (int32_t)apid;
                    break;
                }
            }
        }
        OP3_VBUS_UNMAP_IO(core, OP3_VBUS_SPMI_CORE_SIZE);
    }

    if (found_apid < 0) {
        /* Fail-safe fallback to §7.113 keep-valid mode so USB is never bricked. */
        u->fallback_force = 1U;
        OP3_VBUS_LOG_DWORD(L"UsbVbusPmiChan",
            (arb_ver < OP3_VBUS_SPMI_VERSION_V2_MIN) ? 0xEEEE0002U : 0xFFFFFFFFU);
        op3_usb_vbus_pmi_tick(u);
        return;
    }

    ULONGLONG obs_phys = OP3_VBUS_SPMI_OBSRVR_PHYS +
                         ((ULONGLONG)(ULONG)found_apid * OP3_VBUS_SPMI_APID_STRIDE);
    u->spmi_obsrvr = (volatile ULONG *)OP3_VBUS_MAP_IO(
        obs_phys, OP3_VBUS_SPMI_CH_MAP_SIZE, OP3_VBUS_PAGE_RW_NOCACHE);
    if (!u->spmi_obsrvr) {
        u->fallback_force = 1U;
        OP3_VBUS_LOG_DWORD(L"UsbVbusPmiChan", 0xEEEE0003U);
        op3_usb_vbus_pmi_tick(u);
        return;
    }

    u->apid = (USHORT)found_apid;
    u->pmi_ok = 1U;
    OP3_VBUS_LOG_DWORD(L"UsbVbusPmiChan", (ULONG)u->apid);

    /* Read PERPH_TYPE (+0x04) & PERPH_SUBTYPE (+0x05) for telemetry verification. */
    UCHAR ptype = 0U, psub = 0U;
    if (op3_vbus_spmi_readb(u, OP3_VBUS_REG_PERPH_TYPE, &ptype) == 0 &&
        op3_vbus_spmi_readb(u, OP3_VBUS_REG_PERPH_SUBTYPE, &psub) == 0) {
        OP3_VBUS_LOG_DWORD(L"UsbVbusPmiType", ((ULONG)psub << 8) | (ULONG)ptype);
    }

    /* Take immediate boot sample before UFN0 starts. */
    op3_usb_vbus_pmi_tick(u);
}

/* Called during op3_stop_hw() AFTER op3_fpc_thread has been joined. */
static __attribute__((noinline)) void op3_usb_vbus_pmi_stop(OP3_USB_VBUS_CTX *u) {
    if (!u) return;
    op3_vbus_unmap_all(u);
    u->acpi_dev = 0;
    u->pmi_ok = 0U;
    u->fallback_force = 0U;
    u->fallback_notified = 0U;
    u->inited = 0U;
}

#endif /* OP3_USB_VBUS_PMI_INC_C */
