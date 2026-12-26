/* ---- UFS sleep (Run 27) ----
 * The disk link and controller ran all night: 62 mA, a quarter of the standby drain (Run 26). The
 * controller has no auto-hibernate and storufs none in software, so it is done here.
 *
 * storport reaches the miniport only through one table (RAID_ADAPTER_EXTENSION + 0x188 -> its
 * HW_INITIALIZATION_DATA). StartIo, ResetBus, AdapterControl and UnitControl go through hib_call, which
 * wakes the link first; the interrupt routine is kept off while the clocks are stopped.
 * To sleep: standby idle, no call and an empty doorbell for three looks in a row, then DME_HIBERNATE_ENTER
 * and the clocks off, in the order Android uses. No Windows driver touches these clocks after boot.
 * Any failure: clocks on, one bus reset from the thread, no further sleep until the next boot. */
#define HIB_TABLE         0x188U
#define HIB_IS_UIC        0x470U        /* power mode, hibernate exit, hibernate enter, command done */
#define HIB_LOOKS         3U
#define HCI(off)          g_ufs.hci[(off) >> 2]

__declspec(dllimport) KIRQL KeGetCurrentIrql(void);
typedef ULONG (*HIB_FN)(ULONG, ULONG, ULONG, ULONG);
enum { HIB_IO, HIB_RESET, HIB_ADAPTER, HIB_UNIT, HIB_ISR, HIB_FNS };
static const UCHAR g_hib_slot[HIB_FNS] = { 0x0CU >> 2, 0x18U >> 2, 0x4CU >> 2, 0x7CU >> 2, 0x10U >> 2 };
/* StartIo minus each of them in storufs.sys 14393: proves table and build. */
static const USHORT g_hib_diff[HIB_FNS] = { 0U, 0x102CU, 0x0E04U, 0x0D2CU, 0x0FD4U };

static struct {
    volatile ULONG *table;
    HIB_FN          fn[HIB_FNS];
    KSPIN_LOCK      lock;
    volatile ULONG  asleep, gated, calls, inside;
    ULONG           looks, seen, ie, cfg1, broken;
    ULONGLONG       since;
    /* record, registry value UfsHib */
    ULONG           rec[24];
} g_hib;
/* rec: 0 layout | 1 hooked | 2 sleeps | 3 wakes | 4 busy looks | 5 longest enter us | 6 longest exit us |
 * 7 ms slept | 8 failed step | 9 IS then | 10 HCS then | 11..15 UECPA..UECDME then | 16 IS seen after exit, ORed |
 * 17 self test sleeps | 18 clocks still running when gated (bit per clock) | 19 bus reset status */

/* Branch enable registers, off in this order and on in reverse: page index << 12 | offset. */
static const USHORT g_hib_clk[] = {
    0x3014U /* aggre2 axi */, 0x0038U /* sys noc axi */, 0x0008U /* axi */, 0x100CU /* unipro */, 0x1010U /* ice */,
    0x0010U /* tx cfg */, 0x0014U /* rx cfg */, 0x0018U /* tx symbol */, 0x001CU /* rx symbol */, 0x000CU /* ahb */
};
#define HIB_CLKS          (sizeof(g_hib_clk) / sizeof(g_hib_clk[0]))
#define HIB_NO_WAIT       0x180U        /* symbol clocks come from the link itself: running only once it is up */

static volatile ULONG *hib_clk(ULONG i) {
    ULONG r = g_hib_clk[i], page = r >> 12;
    return (page == 0U ? g_ufs.gcc75 : page == 1U ? g_ufs.gcc76 : g_ufs.gcc83) + ((r & 0xFFFU) >> 2);
}

static void hib_clocks(ULONG on) {
    for (ULONG n = 0; n < HIB_CLKS; ++n) {
        ULONG i = on ? HIB_CLKS - 1U - n : n;
        volatile ULONG *c = hib_clk(i);
        *c = on ? *c | 1U : *c & ~1U;
        OP3_SLIDER_DSB();
        ULONG want = on ? 0U : 0x80000000U, us = 0U;
        if (on && (HIB_NO_WAIT >> i & 1U)) continue;
        while ((*c & 0x80000000U) != want && us++ < (on ? 1000U : 50U)) KeStallExecutionProcessor(1U);
        if (!on) g_hib.rec[18] = (g_hib.rec[18] & ~(1U << i)) | ((*c >> 31 ^ 1U) << i);
    }
}

static ULONG hib_uic(ULONG cmd, ULONG done) {
    ULONG is = 0U;
    if (!(HCI(0x30U) & 8U)) return 0U;                 /* UCRDY */
    HCI(0x20U) = HIB_IS_UIC;
    HCI(0x94U) = 0U;
    HCI(0x98U) = 0U;
    HCI(0x9CU) = 0U;
    OP3_SLIDER_DSB();
    HCI(0x90U) = cmd;
    OP3_SLIDER_DSB();
    for (ULONG i = 0; i < 10000U && !(is & done); ++i) {
        KeStallExecutionProcessor(5U);
        is = HCI(0x20U);
    }
    ULONG ok = (is & done) && (HCI(0x30U) >> 8 & 7U) == 1U; /* PWR_LOCAL */
    if (ok) HCI(0x20U) = HIB_IS_UIC;
    return ok;
}

static void hib_failed(ULONG step) {
    g_hib.rec[8] = step;
    g_hib.rec[9] = HCI(0x20U);
    g_hib.rec[10] = HCI(0x30U);
    for (ULONG i = 0; i < 5U; ++i) g_hib.rec[11U + i] = HCI(0x38U + 4U * i);
    g_hib.broken = 1U;
}

static void hib_max(ULONG i, ULONGLONG t0) {
    ULONG us = (ULONG)(KeQueryInterruptTimePrecise(&(ULONGLONG){ 0 }) - t0) / 10U;
    if (us > g_hib.rec[i]) g_hib.rec[i] = us;
}

/* Lock held, link asleep. */
static void hib_exit_locked(void) {
    ULONGLONG t0 = KeQueryInterruptTimePrecise(&(ULONGLONG){ 0 });
    if (g_hib.gated) {
        hib_clocks(1U);
        HCI(0xDCU) = g_hib.cfg1;                       /* reference clock of the disk */
        OP3_SLIDER_DSB();
        KeStallExecutionProcessor(5U);
    }
    ULONG ok = hib_uic(0x18U, 0x20U);
    if (!ok) hib_failed(3U);
    ULONG is = HCI(0x20U);
    g_hib.rec[16] |= is;
    if (ok && (is & 4U)) {                             /* link noise of the sleep itself */
        for (ULONG i = 0; i < 5U; ++i) (void)HCI(0x38U + 4U * i);
        HCI(0x20U) = 4U;
    }
    g_hib.gated = 0U;
    OP3_SLIDER_DSB();
    HCI(0x24U) = g_hib.ie;
    OP3_SLIDER_DSB();
    g_hib.rec[3]++;
    g_hib.rec[7] += (ULONG)(t0 - g_hib.since) / 10000U;
    hib_max(6U, t0);
}

/* Any IRQL. The lock is only ever held at DISPATCH_LEVEL and never by an interrupt routine. */
static __attribute__((noinline)) void hib_wake(void) {
    KIRQL irql = KeGetCurrentIrql() & 0xFFU, old = 0U;
    if (irql < 2U) old = KeAcquireSpinLockRaiseToDpc(&g_hib.lock);
    else while (__atomic_exchange_n((ULONG *)&g_hib.lock, 1U, __ATOMIC_ACQUIRE)) { }
    if (g_hib.asleep) {
        hib_exit_locked();
        __atomic_store_n(&g_hib.asleep, 0U, __ATOMIC_SEQ_CST);
    }
    /* The thread looks for the next quiet moment. Under the lock: after hib_stop there is no thread. */
    if (irql <= 2U && g_hib.rec[1]) KeSetEvent(&g_diag.first, 0, 0);
    if (irql < 2U) KeReleaseSpinLock(&g_hib.lock, old);
    else __atomic_store_n((ULONG *)&g_hib.lock, 0U, __ATOMIC_RELEASE);
}

static ULONG hib_call(ULONG i, ULONG a, ULONG b, ULONG c, ULONG d) {
    __atomic_add_fetch(&g_hib.calls, 1U, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_hib.inside, 1U, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&g_hib.asleep, __ATOMIC_SEQ_CST)) hib_wake();
    ULONG r = g_hib.fn[i](a, b, c, d);
    __atomic_sub_fetch(&g_hib.inside, 1U, __ATOMIC_SEQ_CST);
    return r;
}
static ULONG hib_io(ULONG a, ULONG b, ULONG c, ULONG d)      { return hib_call(HIB_IO, a, b, c, d); }
static ULONG hib_reset(ULONG a, ULONG b, ULONG c, ULONG d)   { return hib_call(HIB_RESET, a, b, c, d); }
static ULONG hib_adapter(ULONG a, ULONG b, ULONG c, ULONG d) { return hib_call(HIB_ADAPTER, a, b, c, d); }
static ULONG hib_unit(ULONG a, ULONG b, ULONG c, ULONG d)    { return hib_call(HIB_UNIT, a, b, c, d); }
static ULONG hib_isr(ULONG a, ULONG b, ULONG c, ULONG d) {
    return g_hib.gated ? 0U : g_hib.fn[HIB_ISR](a, b, c, d);
}
static const HIB_FN g_hib_new[HIB_FNS] = { hib_io, hib_reset, hib_adapter, hib_unit, hib_isr };

/* Nothing for the controller to do and nothing half done. */
static ULONG hib_quiet(void) {
    return !g_hib.inside && !HCI(0x58U) && !HCI(0x78U) && !(HCI(0x20U) & HCI(0x24U)) &&
           (HCI(0x30U) & 0x0FU) == 0x0FU && HCI(0x34U) == 1U && HCI(0x24U) != 0U;
}

/* Thread only. One look; the third quiet one in a row puts the link to sleep. */
static __attribute__((noinline)) void hib_try(void) {
    if (!g_hib.rec[1] || g_hib.broken || g_hib.asleep) return;
    ULONG calls = g_hib.calls;
    if (calls != g_hib.seen || !hib_quiet()) {
        g_hib.seen = calls;
        g_hib.looks = 0U;
        g_hib.rec[4]++;
        return;
    }
    if (++g_hib.looks < HIB_LOOKS) return;
    g_hib.looks = 0U;
    KIRQL old = KeAcquireSpinLockRaiseToDpc(&g_hib.lock);
    __atomic_store_n(&g_hib.asleep, 1U, __ATOMIC_SEQ_CST);
    /* A call that came before this line is counted, a later one waits for the lock. */
    if (g_hib.calls != calls || !hib_quiet()) {
        __atomic_store_n(&g_hib.asleep, 0U, __ATOMIC_SEQ_CST);
        KeReleaseSpinLock(&g_hib.lock, old);
        return;
    }
    ULONGLONG t0 = KeQueryInterruptTimePrecise(&(ULONGLONG){ 0 });
    g_hib.ie = HCI(0x24U);
    HCI(0x24U) = 0U;
    OP3_SLIDER_DSB();
    if (hib_uic(0x17U, 0x40U)) {
        g_hib.cfg1 = HCI(0xDCU);
        KeStallExecutionProcessor(5U);
        HCI(0xDCU) = g_hib.cfg1 & ~0x04000000U;
        OP3_SLIDER_DSB();
        (void)HCI(0xDCU);
        g_hib.gated = 1U;
        hib_clocks(0U);
        g_hib.rec[2]++;
        g_hib.since = t0;
        hib_max(5U, t0);
    } else {
        hib_failed(2U);
        HCI(0x24U) = g_hib.ie;
        __atomic_store_n(&g_hib.asleep, 0U, __ATOMIC_SEQ_CST);
    }
    KeReleaseSpinLock(&g_hib.lock, old);
}

static void hib_save(void) {
    reg_log_value(L"UfsHib", 3U /* REG_BINARY */, g_hib.rec, sizeof(g_hib.rec));
}

static ULONG hib_hook(void) {
    DEVICE_OBJECT *fdo = g_ufs.port_file ? ((DEVICE_OBJECT **)g_ufs.port_file)[1] : 0;
    UCHAR *ext = fdo ? (UCHAR *)fdo->DeviceExtension : 0;
    if (!ext || *(PVOID *)(ext + 4U) != (PVOID)fdo) return 0xE1U;
    volatile ULONG *t = *(volatile ULONG **)(ext + HIB_TABLE);
    if (!MmIsAddressValid((PVOID)t) || t[0] != 0x80U || t[1] != 0x11U) return 0xE2U;
    if (g_hib.table) {                                 /* device restarted: the hooks are still in place */
        for (ULONG i = 0; i < HIB_FNS; ++i) if (t[g_hib_slot[i]] != (ULONG)g_hib_new[i]) return 0xE5U;
        return g_hib.table == t ? 1U : 0xE5U;
    }
    for (ULONG i = 0; i < HIB_FNS; ++i)
        if (t[g_hib_slot[0]] - t[g_hib_slot[i]] != g_hib_diff[i]) return 0xE3U;
    if (HCI(0x00U) != 0x0107001FU || HCI(0x08U) != 0x00010100U) return 0xE4U;   /* CAP, VER as read on this phone */
    for (ULONG i = 0; i < HIB_FNS; ++i) g_hib.fn[i] = (HIB_FN)t[g_hib_slot[i]];
    KeInitializeSpinLock(&g_hib.lock);
    OP3_SLIDER_DSB();
    for (ULONG i = HIB_FNS; i-- > 0U;) t[g_hib_slot[i]] = (ULONG)g_hib_new[i];   /* StartIo last */
    g_hib.table = t;
    return 1U;
}

/* After a failure the link is in an unknown state: one reset now, while the phone is still awake. */
static void hib_repair(void) {
    if (g_hib.broken != 1U) return;
    g_hib.broken = 2U;
    g_hib.rec[19] = (ULONG)op3_ufs_reset_bus();
    (void)op3_ufs_end_hold();
    hib_save();
}

/* A short sleep with the phone awake, so that a failure shows up at once and not at night. */
static __attribute__((noinline)) void hib_start(PVOID stop) {
    LONGLONG settle = -300000000LL, look = -200000LL, hold = -500000LL;
    g_hib.rec[0] = 271U;
    if (KeWaitForSingleObject(stop, 0, 0, 0, &settle) == 0) return;
    ULONG st = hib_hook();
    if (st != 1U) g_hib.rec[8] = st;
    else g_hib.rec[1] = 1U;
    hib_save();
    for (ULONG i = 0; i < 1500U && g_hib.rec[17] < 5U && !g_hib.broken && st == 1U; ++i) {
        if (KeWaitForSingleObject(stop, 0, 0, 0, &look) == 0) return;
        hib_try();
        if (!g_hib.asleep) continue;
        (void)KeWaitForSingleObject(stop, 0, 0, 0, &hold);
        hib_wake();
        g_hib.rec[17]++;
    }
    hib_repair();
    hib_save();
}

/* The hooks stay: storport may have read a slot already, and nothing here can tell when it is
 * done with it. The thread is gone, so the link can never go to sleep again; every hook
 * just passes the call on and no longer touches a register. The caller may unmap them after this: whoever
 * was waking the link held the lock that hib_wake takes here. The image is never unloaded (DriverEntry). */
static __attribute__((noinline)) void hib_stop(void) {
    if (!g_hib.table) return;
    __atomic_store_n(&g_hib.rec[1], 0U, __ATOMIC_SEQ_CST);
    hib_wake();
}
