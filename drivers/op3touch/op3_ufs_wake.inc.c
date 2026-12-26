/* ---- UFS wake watchdog (Run 20, unchanged since) ----
 * Since the Run 22 boot image keeps the UFS reference clock on, the link survives sleep and this only
 * guards against surprises.
 *
 * After a battery sleep with CXO off the UFS link is gone and the first disk request hangs until
 * storport's own timers reset the adapter about 30 s later (Run 13 and Run 14 logs).
 *
 * When the user wakes the phone this thread reads one block from the disk and, if the controller is
 * dead, issues that reset at once (IOCTL_STORAGE_RESET_BUS -> HwResetBus) and ends the 4 s hold.
 *
 * Background wakes are left alone. They mostly last 11 to 175 ms and a reset takes about 640 ms, so
 * it ran on into the next sleep: 26 s lost in one Run 15 log, then a phone that never came back.
 * After the screen goes off the platform stays awake for 5 s, enough for a reset under way.
 * Each stall is recorded in Parameters\UfsWkN.
 */
#include "op3_ufs_decide.inc.c"
#include "op3_rpm_diag.inc.c"
#define UFS_IOCTL_RESET_BUS       0x002D5000U
#define UFS_PROBE_BYTES           4096U
#define UFS_LOOK_100NS            200000LL     /* 20 ms */
#define UFS_REC_DWORDS            64U
#define UFS_SNAP_DWORDS           13U
/* storport 14393 RAID_ADAPTER_EXTENSION: hold timer, its DPC, DPC routine page offset */
#define STORPORT_HOLD_TIMER       0xAE8U
#define STORPORT_HOLD_DPC         0xB18U
#define STORPORT_HOLD_DPC_LOW12   0x3CDU

__declspec(dllimport) BOOLEAN KeCancelTimer(PVOID);
__declspec(dllimport) BOOLEAN KeSetTimer(PVOID, LONGLONG, PVOID);

/* {307BCC77-E09B-43CE-8D97-46756FFB04A7}: goes to 0 at every wake, background ones too: only counted */
static const GUID g_guid_wake_first = {
    0x307BCC77U, 0xE09BU, 0x43CEU, { 0x8DU, 0x97U, 0x46U, 0x75U, 0x6FU, 0xFBU, 0x04U, 0xA7U }
};
/* {E1233993-EAA4-470F-9DE7-A351C1B6FB71}: low power epoch, 0 = left: the user woke the phone */
static const GUID g_guid_low_power_epoch = {
    0xE1233993U, 0xEAA4U, 0x470FU, { 0x9DU, 0xE7U, 0xA3U, 0x51U, 0xC1U, 0xB6U, 0xFBU, 0x71U }
};

#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
static struct {
    KEVENT          signal;      /* SynchronizationEvent */
    KEVENT          io_done;
    IO_STATUS_BLOCK iosb;
    PVOID           cb[2];
    OP3_WORKER      worker;
    PVOID           disk_file, port_file;
    DEVICE_OBJECT  *disk_dev, *port_dev;
    volatile ULONG *gcc75, *gcc76, *gcc83, *gcc88, *hci;
    volatile ULONG  visible, wakes;
    volatile ULONGLONG wake_time, signal_time;
    ULONG           probes, stalls, resets, logged;
    ULONG           rec[UFS_REC_DWORDS];
} g_ufs;
static UCHAR g_ufs_buf[UFS_PROBE_BYTES] __attribute__((aligned(4096)));

static NTSTATUS op3_ufs_signal_cb(const GUID *guid, PVOID val, ULONG len, PVOID ctx) {
    (void)ctx;
    if (!guid || !val || len < sizeof(ULONG)) return STATUS_SUCCESS;
    ULONG on = *(const ULONG *)val == 0U;
    if (guid->Data1 == 0x307BCC77U) {
        if (on) {
            g_ufs.wakes++;
            g_ufs.wake_time = KeQueryInterruptTime();
            g_diag.want = 1U;
        }
        g_diag.idle = !on;
        KeSetEvent(&g_diag.first, 0, 0);
        return STATUS_SUCCESS;
    }
    g_ufs.visible = on;
    if (on) {
        g_ufs.signal_time = KeQueryInterruptTime();
        KeSetEvent(&g_ufs.signal, 0, 0);
    } else {
        g_diag.sleep_time = KeQueryInterruptTime();
    }
    return STATUS_SUCCESS;
}

/* Host registers are read only while GCC reports the UFS AHB branch running: an access with the
 * branch gated hangs the bus. None of the registers below has read side effects. */
static void op3_ufs_snap(ULONG *out) {
    out[0] = g_ufs.gcc75[0x004U >> 2];   /* GCC_UFS_GDSCR */
    out[1] = g_ufs.gcc75[0x008U >> 2];   /* GCC_UFS_AXI_CBCR */
    out[2] = g_ufs.gcc75[0x00CU >> 2];   /* GCC_UFS_AHB_CBCR */
    out[3] = g_ufs.gcc75[0x018U >> 2];   /* GCC_UFS_TX_SYMBOL_0_CBCR */
    out[4] = g_ufs.gcc75[0x01CU >> 2];   /* GCC_UFS_RX_SYMBOL_0_CBCR */
    out[5] = g_ufs.gcc76[0x00CU >> 2];   /* GCC_UFS_UNIPRO_CORE_CBCR */
    out[6] = g_ufs.gcc88[0x008U >> 2];   /* GCC_UFS_CLKREF_EN */
    if ((out[2] & 0x80000001U) != 1U || (out[0] & 0x80000000U) == 0U) {
        for (ULONG i = 7U; i < UFS_SNAP_DWORDS; ++i) out[i] = 0xDEADDEADU;
        return;
    }
    out[7]  = g_ufs.hci[0x20U >> 2];     /* IS */
    out[8]  = g_ufs.hci[0x24U >> 2];     /* IE */
    out[9]  = g_ufs.hci[0x30U >> 2];     /* HCS */
    out[10] = g_ufs.hci[0x34U >> 2];     /* HCE */
    out[11] = g_ufs.hci[0x58U >> 2];     /* UTRLDBR */
    out[12] = g_ufs.hci[0x78U >> 2];     /* UTMRLDBR */
}

static ULONG op3_ufs_ms_since(ULONGLONG t0) {
    return (ULONG)(KeQueryInterruptTime() - t0) / 10000U;
}

static DEVICE_OBJECT *op3_ufs_open(const WCHAR *path, PVOID *file) {
    UNICODE_STRING name;
    DEVICE_OBJECT *dev = 0;
    RtlInitUnicodeString(&name, path);
    if (!NT_SUCCESS(IoGetDeviceObjectPointer(&name, 0x80U /* FILE_READ_ATTRIBUTES */, file, &dev))) {
        *file = 0;
        return 0;
    }
    return dev;
}

static NTSTATUS op3_ufs_reset_bus(void) {
    KEVENT ev;
    IO_STATUS_BLOCK iosb = { 0, 0 };
    ULONG path_id = 0U;
    KeInitializeEvent(&ev, 0, 0);
    IRP *irp = IoBuildDeviceIoControlRequest(UFS_IOCTL_RESET_BUS, g_ufs.port_dev, &path_id, sizeof(path_id),
                                             0, 0, 0, &ev, &iosb);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    NTSTATUS st = IofCallDriver(g_ufs.port_dev, irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, 0, 0, 0, 0);
        st = iosb.Status;
    }
    return st;
}

/* Fire the pending hold timer now. The DPC then drops the pause exactly once, as it would after
 * 4 s; KeCancelTimer returning TRUE proves it had not run yet. Layout is checked first. */
static ULONG op3_ufs_end_hold(void) {
    DEVICE_OBJECT *fdo = ((DEVICE_OBJECT **)g_ufs.port_file)[1]; /* FILE_OBJECT.DeviceObject */
    UCHAR *ext = fdo ? (UCHAR *)fdo->DeviceExtension : 0;
    if (!ext || *(PVOID *)(ext + 4U) != (PVOID)fdo) return 0xE1U;
    UCHAR *timer = ext + STORPORT_HOLD_TIMER;
    UCHAR *dpc = ext + STORPORT_HOLD_DPC;
    if ((timer[0] & 0xFEU) != 8U || dpc[0] != 0x13U) return 0xE2U;
    if ((*(ULONG *)(dpc + 0xCU) & 0xFFFU) != STORPORT_HOLD_DPC_LOW12 ||
        *(PVOID *)(dpc + 0x10U) != (PVOID)fdo) return 0xE3U;
    if (!KeCancelTimer(timer)) return 2U;
    (void)KeSetTimer(timer, -1LL, dpc);
    return 1U;
}

static ULONG op3_ufs_state(void) {
    if ((g_ufs.gcc75[0x00CU >> 2] & 0x80000001U) != 1U || !(g_ufs.gcc75[0x004U >> 2] & 0x80000000U)) return 0U;
    return ufs_link_dead(g_ufs.hci[0x20U >> 2], g_ufs.hci[0x24U >> 2], g_ufs.hci[0x30U >> 2]);
}

/* rec: 0 seq | 1 background and other wakes so far | 2 ms first wake signal->user wake | 3 resets |
 * 4 reset NTSTATUS | 5 end_hold result | 6 ms user wake->reset sent | 7 ms ->last reset returned |
 * 8 ms ->read done | 9 read NTSTATUS | 10 total probes | 11 total stalls | 12.. snap at signal |
 * 25.. snap before the first reset | 38..42 UECPA,UECDL,UECN,UECT,UECDME (read on a stall only:
 * they clear on read) | 43.. snap after the reset | 56 dead when reset | 57 user wakes during the read |
 * 63 layout */
static void op3_ufs_probe(void) {
    ULONG *r = g_ufs.rec;
    ULONGLONG t0 = g_ufs.signal_time;
    LONGLONG offset = 0;
    LONGLONG wait = -UFS_LOOK_100NS;
    PVOID objs[2] = { &g_ufs.io_done, &g_ufs.signal };
    UFS_DECIDE dec = { 0U, 0U, 0U, 0U };

    mem_zero(r, sizeof(g_ufs.rec));
    r[0] = ++g_ufs.probes;
    r[1] = g_ufs.wakes;
    r[2] = (ULONG)(t0 - g_ufs.wake_time) / 10000U;
    r[63] = 20U;
    op3_ufs_snap(&r[12]);
    KeInitializeEvent(&g_ufs.io_done, 0, 0);
    IRP *irp = IoBuildSynchronousFsdRequest(3U /* IRP_MJ_READ */, g_ufs.disk_dev, g_ufs_buf,
                                            UFS_PROBE_BYTES, &offset, &g_ufs.io_done, &g_ufs.iosb);
    if (!irp) return;
    NTSTATUS st = IofCallDriver(g_ufs.disk_dev, irp);
    if (st == STATUS_PENDING) {
        for (;;) {
            /* Screen off again: nothing to do before the read or the next user wake. */
            st = KeWaitForMultipleObjects(2U, objs, 1U /* WaitAny */, 0U, 0U, 0U,
                                          g_ufs.visible ? &wait : 0, 0);
            if (st == 0) break;
            ULONG now = op3_ufs_ms_since(t0);
            if (st == 1) {
                ufs_decide_wake(&dec, now);
                r[57]++;
                continue;
            }
            ULONG dead = op3_ufs_state();
            if (!g_ufs.visible || !ufs_decide(&dec, now, dead)) continue;
            if (r[3]++ == 0U) {
                g_ufs.stalls++;
                op3_ufs_snap(&r[25]);
                if (r[25 + 7] != 0xDEADDEADU) {
                    for (ULONG i = 0; i < 5U; ++i) r[38U + i] = g_ufs.hci[(0x38U >> 2) + i];
                }
                r[6] = op3_ufs_ms_since(t0);
                r[56] = dead;
            }
            r[4] = (ULONG)op3_ufs_reset_bus();
            r[5] = NT_SUCCESS((NTSTATUS)r[4]) ? op3_ufs_end_hold() : 0xE0U;
            g_ufs.resets++;
            r[7] = op3_ufs_ms_since(t0);
            ufs_decide_reset_done(&dec, r[7]);
            op3_ufs_snap(&r[43]);
        }
        st = g_ufs.iosb.Status;
    }
    r[8] = op3_ufs_ms_since(t0);
    r[9] = (ULONG)st;
    r[10] = g_ufs.probes;
    r[11] = g_ufs.stalls;
    /* Registry writes touch the disk, so only after it answers: all stalls, first four normal ones. */
    if (r[3] != 0U || r[8] >= 200U || g_ufs.logged < 4U) {
        WCHAR name[] = L"UfsWk0";
        name[5] = (WCHAR)(L'0' + (g_ufs.logged++ & 7U));
        reg_log_value(name, 3U /* REG_BINARY */, r, sizeof(g_ufs.rec));
    }
}

#include "op3_ufs_hib.inc.c"

static void op3_ufs_thread(PVOID ctx) {
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)ctx;
    LONGLONG second = -10000000LL, look = -300000LL;
    PVOID wait_objs[3] = { &d->stop_event, &g_ufs.signal, &g_diag.first };
    (void)KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);
    for (ULONG i = 0; i < 60U && !d->stop_flag; ++i) {
        if (!g_ufs.disk_dev) g_ufs.disk_dev = op3_ufs_open(L"\\Device\\Harddisk0\\DR0", &g_ufs.disk_file);
        if (!g_ufs.port_dev) g_ufs.port_dev = op3_ufs_open(L"\\Device\\RaidPort0", &g_ufs.port_file);
        if (g_ufs.disk_dev && g_ufs.port_dev) break;
        KeWaitForSingleObject(&d->stop_event, 0, 0, 0, &second);
    }
    if (g_ufs.disk_dev) diag_start();
    if (g_ufs.disk_dev && g_ufs.port_dev) hib_start(&d->stop_event);
    while (!d->stop_flag) {
        ULONG hib = g_diag.idle && !g_ufs.visible && g_hib.rec[1] && !g_hib.broken && !g_hib.asleep;
        NTSTATUS st = KeWaitForMultipleObjects(3U, wait_objs, 1U /* WaitAny */, 0U, 0U, 0U, hib ? &look : 0, 0);
        if (d->stop_flag) break;
        if (st == 1) hib_wake();                    /* the user is here: do not wait for the first request */
        hib_repair();
        if (st == 0x102 /* STATUS_TIMEOUT */) {
            hib_try();
            continue;
        }
        if (g_diag.want) diag_take();               /* memory only, about 1 ms */
        /* Right after boot 307BCC77 may already say idle, so the user must be away too. */
        votes_lift(g_diag.idle && !g_ufs.visible);
        if (g_diag.idle && !g_ufs.visible) standby_notes();
        if (st != 1 || !g_ufs.disk_dev || !g_ufs.port_dev) continue;
        op3_ufs_probe();
        diag_log(g_ufs.wakes);                      /* the disk answers now */
        hib_save();
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static volatile ULONG *op3_ufs_map(ULONG phys) {
    return (volatile ULONG *)MmMapIoSpaceEx(phys, 0x1000U, PAGE_READWRITE_NOCACHE);
}

static void op3_ufs_wake_stop(void) {
    for (ULONG i = 0; i < 2U; ++i) {
        op3_unreg_power(&g_ufs.cb[i]);
    }
    op3_worker_join(&g_ufs.worker);
    diag_stop();
    hib_stop();
    if (g_ufs.disk_file) ObfDereferenceObject(g_ufs.disk_file);
    if (g_ufs.port_file) ObfDereferenceObject(g_ufs.port_file);
    if (g_ufs.gcc75) MmUnmapIoSpace((PVOID)g_ufs.gcc75, 0x1000U);
    if (g_ufs.gcc76) MmUnmapIoSpace((PVOID)g_ufs.gcc76, 0x1000U);
    if (g_ufs.gcc83) MmUnmapIoSpace((PVOID)g_ufs.gcc83, 0x1000U);
    if (g_ufs.gcc88) MmUnmapIoSpace((PVOID)g_ufs.gcc88, 0x1000U);
    if (g_ufs.hci) MmUnmapIoSpace((PVOID)g_ufs.hci, 0x1000U);
    mem_zero(&g_ufs, sizeof(g_ufs));
}

static void op3_ufs_wake_start(OP3_DEV_EXT *d) {
    if (g_ufs.worker.handle) return;
    KeInitializeEvent(&g_ufs.signal, 1U /* SynchronizationEvent */, 0);
    KeInitializeEvent(&g_diag.first, 1U /* SynchronizationEvent */, 0);
    g_ufs.gcc75 = op3_ufs_map(0x00375000U);
    g_ufs.gcc76 = op3_ufs_map(0x00376000U);
    g_ufs.gcc83 = op3_ufs_map(0x00383000U);
    g_ufs.gcc88 = op3_ufs_map(0x00388000U);
    g_ufs.hci   = op3_ufs_map(0x00624000U);
    if (!g_ufs.gcc75 || !g_ufs.gcc76 || !g_ufs.gcc83 || !g_ufs.gcc88 || !g_ufs.hci) return;
    if (!NT_SUCCESS(op3_worker_start(&g_ufs.worker,op3_ufs_thread,d))) return;
    (void)PoRegisterPowerSettingCallback(d->fdo, &g_guid_wake_first, op3_ufs_signal_cb, 0, &g_ufs.cb[0]);
    (void)PoRegisterPowerSettingCallback(d->fdo, &g_guid_low_power_epoch, op3_ufs_signal_cb, 0, &g_ufs.cb[1]);
}
#pragma clang attribute pop
