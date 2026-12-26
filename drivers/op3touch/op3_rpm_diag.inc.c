/* ---- What Windows asks the power controller (RPM) for while the phone sleeps (Run 26) ----
 * Measured with Run 21: in standby the memory and the buses kept running, about 630 mW all night.
 *   - \_SB.AMSS holds floors of 547/200/100 MHz on memory and two buses for the modem, in sleep too.
 *     votes_lift lowers the memory one to 83.9 MHz while the platform idles in standby. Our own "awake
 *     only" request keeps it for every moment the CPU runs, and what others ask for still counts.
 * Run 23 lowered all three (memory to 0), slowed the crypto clock and asked for more voltage: the phone
 * reset itself after 7 min of sleep on battery. 83.9 MHz is what memory really ran at during its 4.7 h
 * of sleep on the charger, without trouble. The buses and the crypto clock stay as Windows leaves them,
 * which also keeps the nominal voltage the UFS core clocks need.
 *
 * Record for each wake after 60 s or more of sleep (memory-only snapshot, written once the disk is up):
 *   RpmP1         first page of the RPM data RAM (sleep and rail counters) at the last wake, zero at boot
 *   RpmM1         counters of APSS, modem, ADSP and SLPI, 20 dwords each, at the same moment
 *   RpmV0, RpmV1  every request qcpep8996.sys has sent to the RPM, with its active and sleep value
 *   RpmI          status, see diag_take
 *   RpmS          Run 26: { ms since screen off, fuel gauge registers 08..0B } at every wake; byte 1 is
 *                 the charge, 255 = full
 * Both physical ranges are ones qcpep maps itself (the hypervisor hides the rest of the RPM RAM).
 * qcpep offsets below belong to one build, checked by time stamp, checksum and size.
 */
/* Outside the size-optimised part: there a 64-bit division would need a runtime library call. */
static __attribute__((noinline)) ULONG diag_ms(ULONGLONG t) { return (ULONG)(t / 10000U); }

#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#define QCPEP_SIZE        0x00179000U
#define QCPEP_STAMP       0x5892DE40U
#define QCPEP_CHECKSUM    0x00166FDBU
#define QCPEP_LOCK        0x0011FAA8U    /* -> object with the RPM client KMUTEX at +0xC */
#define QCPEP_RPM         0x0013031CU    /* +8 resource count, +0xC resource pointers, sorted */
#define QCPEP_NPA_LINKS   0x0011F618U    /* list of { next, -, name, resource } */
#define QCPEP_NPA_CREATE  0x0005A509U    /* (resource, client name, type, 0, 0) -> client; Thumb */
#define QCPEP_NPA_REQUEST 0x0005A715U    /* (client, state) */
#define QCPEP_NAME        0x000B58B4U    /* "custom": qcpep keeps the pointer, so not a string of ours */
#define NPA_REQUIRED      0x40U          /* counts in both sets */
#define NPA_AWAKE_ONLY    0x800U         /* "suppressible": active set only */
#define DIAG_VOTES        512U
#define DIAG_CHUNK        8192U
#define DIAG_MIN_SLEEP_MS 60000U
#define DIAG_MAX_LOGS     12U
#define DIAG_SOCS         128U

/* info: byte 0 = bit 0 active value sent, bit 1 sleep value sent, bits 4..6 set still to be flushed;
 * byte 1 = active length, byte 2 = sleep length. No sleep value: the RPM keeps the active one. */
typedef struct { ULONG type, id, key, info, act[2], slp[2]; } DIAG_VOTE;

__declspec(dllimport) extern ULONG PsLoadedModuleList[];        /* LIST_ENTRY */
__declspec(dllimport) extern ULONG PsLoadedModuleResource[];
__declspec(dllimport) BOOLEAN  MmIsAddressValid(PVOID);
__declspec(dllimport) int32_t  KeReleaseMutex(PVOID, BOOLEAN);
__declspec(dllimport) BOOLEAN  ExAcquireResourceSharedLite(PVOID, BOOLEAN);
__declspec(dllimport) void     ExReleaseResourceLite(PVOID);
__declspec(dllimport) void     KeEnterCriticalRegion(void);
__declspec(dllimport) void     KeLeaveCriticalRegion(void);

static struct {
    KEVENT          first;       /* SynchronizationEvent: any wake */
    volatile ULONG  want, taken, idle;
    volatile ULONGLONG sleep_time;
    volatile ULONG *rpm, *msg;
    ULONG           qcpep;
    ULONG           bad, logs;
    ULONG           info[16];
    ULONG           page[1024];
    ULONG           master[80];
    DIAG_VOTE       vote[DIAG_VOTES];
    ULONG           socs;
    ULONG           soc[DIAG_SOCS][2];
} g_diag;

static ULONG diag_rd(ULONG va) {
    if ((va & 3U) || va < 0x80000000U || !MmIsAddressValid((PVOID)va)) {
        g_diag.bad++;
        return 0U;
    }
    return *(volatile ULONG *)va;
}

/* slot: { buffer pointer, UCHAR present }; buffer: { -, length, capacity, data } */
static ULONG diag_value(ULONG slot, ULONG *out) {
    if (!(diag_rd(slot + 4U) & 0xFFU)) return 0U;
    ULONG buf = diag_rd(slot);
    ULONG len = diag_rd(buf + 4U), data = diag_rd(buf + 0xCU);
    if (len > 0U) out[0] = diag_rd(data);
    if (len > 4U) out[1] = diag_rd(data + 4U);
    return 0x100U | (len & 0xFFU);
}

static __attribute__((noinline)) ULONG diag_votes(ULONG base) {
    ULONG n = 0U, count = diag_rd(base + QCPEP_RPM + 8U), list = diag_rd(base + QCPEP_RPM + 0xCU);
    if (count > 1024U) return 0U;
    for (ULONG i = 0; i < count; ++i) {
        ULONG res = diag_rd(list + i * 4U);
        ULONG keys = res ? diag_rd(res + 8U) : 0U, e = res ? diag_rd(res + 0xCU) : 0U;
        if (keys > 32U) {
            g_diag.bad++;
            continue;
        }
        for (; keys != 0U; --keys, e += 0x30U, ++n) {
            if (n >= DIAG_VOTES) continue;
            DIAG_VOTE *v = &g_diag.vote[n];
            v->id = diag_rd(res);
            v->type = diag_rd(res + 4U);
            v->key = diag_rd(e);
            ULONG a = diag_value(e + 0x04U, v->act), s = diag_value(e + 0x14U, v->slp);
            ULONG due = diag_rd(e + 0x2CU);
            v->info = (a >> 8) | (s >> 8 << 1) | ((a & 0xFFU) << 8) | ((s & 0xFFU) << 16) |
                      ((due & 0xFFU) ? 0x10U : 0U) | ((due & 0xFF00U) ? 0x20U : 0U) | ((due & 0xFF0000U) ? 0x40U : 0U);
        }
    }
    return n;
}

/* ---- requests ---- */
static ULONG npa_client(const char *resource, ULONG type) {
    return ((ULONG (*)(const char *, ULONG, ULONG, ULONG, ULONG))(g_diag.qcpep + QCPEP_NPA_CREATE))
           (resource, g_diag.qcpep + QCPEP_NAME, type, 0U, 0U);
}

static void npa_request(ULONG client, ULONG state) {
    if (client) ((void (*)(ULONG, ULONG))(g_diag.qcpep + QCPEP_NPA_REQUEST))(client, state);
}

#define LIFT_CLOCKS 1U
static const char g_lift_name[LIFT_CLOCKS][12] = { "/clk/bimc" };
static const ULONG g_lift_keep[LIFT_CLOCKS] = { 83887U };          /* kHz */
static struct { ULONG modem, mine, floor; } g_lift[LIFT_CLOCKS];

static ULONG npa_state(ULONG client) {
    return diag_rd(client + 0x1CU + ((diag_rd(client + 0x3CU) & 1U) << 4));
}

static ULONG name_starts(ULONG va, const char *s, ULONG whole) {
    if (va < 0x80000000U) return 0U;
    for (;; ++s, ++va) {
        if (!*s && !whole) return 1U;
        if (!MmIsAddressValid((PVOID)va) || *(volatile char *)va != *s) return 0U;
        if (!*s) return 1U;
    }
}

/* The request of the modem device on this clock. */
static ULONG lift_find(const char *clock) {
    ULONG link = diag_rd(g_diag.qcpep + QCPEP_NPA_LINKS);
    for (ULONG i = 0; link && i < 1024U; ++i, link = diag_rd(link)) {
        if (!name_starts(diag_rd(link + 8U), clock, 1U)) continue;
        ULONG c = diag_rd(diag_rd(link + 0xCU) + 0xCU);
        for (ULONG j = 0; c && j < 64U; ++j, c = diag_rd(c + 4U)) {
            if (diag_rd(c + 0x18U) == NPA_REQUIRED && name_starts(diag_rd(c + 8U), "\\_SB.AMSS", 0U)) return c;
        }
    }
    return 0U;
}

/* idle: standby, nothing running. Thread context only: qcpep takes mutexes. */
static __attribute__((noinline)) void votes_lift(ULONG idle) {
    if (!g_diag.qcpep) return;
    for (ULONG i = 0; i < LIFT_CLOCKS; ++i) {
        ULONG keep = g_lift_keep[i];
        if (idle && !g_lift[i].floor) {
            ULONG c = lift_find(g_lift_name[i]), floor = c ? npa_state(c) : 0U;
            if (floor <= keep) continue;                           /* modem off: nothing to lower */
            if (!g_lift[i].mine) g_lift[i].mine = npa_client(g_lift_name[i], NPA_AWAKE_ONLY);
            if (!g_lift[i].mine) continue;
            if (npa_state(g_lift[i].mine) != floor) npa_request(g_lift[i].mine, floor);
            npa_request(c, keep);
            g_lift[i].modem = c;
            g_lift[i].floor = floor;
        } else if (!idle && g_lift[i].floor) {
            /* unless the modem device has asked for something else meanwhile */
            if (npa_state(g_lift[i].modem) == keep) npa_request(g_lift[i].modem, g_lift[i].floor);
            g_lift[i].floor = 0U;
        }
    }
}

static ULONG diag_is_qcpep(ULONG base) {
    ULONG pe = diag_rd(base + 0x3CU);
    if (pe > 0x400U) return 0U;
    return diag_rd(base + pe + 8U) == QCPEP_STAMP && diag_rd(base + pe + 0x58U) == QCPEP_CHECKSUM;
}

static __attribute__((noinline)) ULONG diag_find_qcpep(void) {
    ULONG found = 0U;
    KeEnterCriticalRegion();
    (void)ExAcquireResourceSharedLite(PsLoadedModuleResource, 1U);
    for (ULONG *m = (ULONG *)PsLoadedModuleList[0]; m != PsLoadedModuleList && !found; m = (ULONG *)m[0]) {
        if (m[8] == QCPEP_SIZE && diag_is_qcpep(m[6])) found = m[6];   /* SizeOfImage, DllBase */
    }
    ExReleaseResourceLite(PsLoadedModuleResource);
    KeLeaveCriticalRegion();
    return found;
}

static void diag_counters(void) {
    if (g_diag.rpm) {
        for (ULONG i = 0; i < 1024U; ++i) g_diag.page[i] = g_diag.rpm[i];
    }
    if (g_diag.msg) {
        for (ULONG i = 0; i < 80U; ++i) g_diag.master[i] = g_diag.msg[((i / 20U * 0x1000U + 0x150U) >> 2) + i % 20U];
    }
}

/* Eight registers in one go over the arbiter's read-only observer channel. No writes to the chip. */
static ULONG rail_read(volatile ULONG *ch, ULONG reg, ULONG *out) {
    ULONG st = 0U;
    ch[0] = (1U << 27) | (reg << 4) | 7U;
    OP3_SLIDER_DSB();
    for (ULONG i = 0; i < 100U && !st; ++i) {
        KeStallExecutionProcessor(1U);
        st = ch[2];
    }
    if (st == 1U) {
        out[0] = ch[6];
        out[1] = ch[7];
    }
    return st & 0xFFU;
}

/* Charge now. Nobody else in this driver uses the fuel gauge's channel. */
static __attribute__((noinline)) void soc_note(void) {
    ULONG out[2] = { 0U, 0U };
    if (g_diag.socs >= DIAG_SOCS) return;
    volatile ULONG *core = (volatile ULONG *)MmMapIoSpaceEx(0x0400F000U, 0x1000U, 0x202U);
    if (!core) return;
    ULONG i = 0U;
    while (i < 512U && ((core[0x200U + i] >> 8) & 0xFFFU) != 0x240U) ++i;
    MmUnmapIoSpace((PVOID)core, 0x1000U);
    if (i == 512U) return;
    volatile ULONG *ch = (volatile ULONG *)MmMapIoSpaceEx(0x04C00000U + i * 0x8000U, 0x1000U, 0x204U);
    if (!ch) return;
    (void)rail_read(ch, 0x04U, out);
    MmUnmapIoSpace((PVOID)ch, 0x1000U);
    g_diag.soc[g_diag.socs][0] = diag_ms(KeQueryInterruptTime() - g_diag.sleep_time);
    g_diag.soc[g_diag.socs++][1] = out[1];
}

static void standby_notes(void) {
    if (!g_diag.socs) soc_note();
}

/* info: 0 layout | 1 qcpep base | 2 requests | 4 unreadable pointers | 5 ms asleep |
 * 6 wakes so far | 7 log number | 8 lock wait status | 9 snapshot time, us | 10 floors lifted (bit per clock) */
static __attribute__((noinline)) void diag_take(void) {
    ULONGLONG t0 = KeQueryInterruptTimePrecise(&(ULONGLONG){ 0 });
    LONGLONG limit = -500000LL;                      /* 50 ms */
    g_diag.want = 0U;
    if (!g_diag.qcpep) return;
    g_diag.bad = 0U;
    diag_counters();
    if (g_diag.socs) soc_note();                     /* a wake from standby, not the one at boot */
    mem_zero(g_diag.info, sizeof(g_diag.info));
    mem_zero(g_diag.vote, sizeof(g_diag.vote));
    ULONG lock = diag_rd(g_diag.qcpep + QCPEP_LOCK) + 0xCU;
    g_diag.info[8] = 0xE1U;
    if ((diag_rd(lock) & 0x7FU) == 2U) {             /* MutantObject */
        g_diag.info[8] = (ULONG)KeWaitForSingleObject((PVOID)lock, 0, 0, 0, &limit);
        if (g_diag.info[8] == 0U) {
            g_diag.info[2] = diag_votes(g_diag.qcpep);
            (void)KeReleaseMutex((PVOID)lock, 0);
        }
    }
    g_diag.info[0] = 27U;
    g_diag.info[1] = g_diag.qcpep;
    g_diag.info[4] = g_diag.bad;
    g_diag.info[5] = diag_ms(t0 - g_diag.sleep_time);
    g_diag.info[9] = (ULONG)(KeQueryInterruptTimePrecise(&(ULONGLONG){ 0 }) - t0) / 10U;
    for (ULONG i = 0; i < LIFT_CLOCKS; ++i) g_diag.info[10] |= g_lift[i].floor ? 1U << i : 0U;
    g_diag.taken = 1U;
}

static void diag_save(const WCHAR *name, PVOID data, ULONG bytes) {
    if (bytes) reg_log_value(name, 3U /* REG_BINARY */, data, bytes);
}

static void diag_log(ULONG wakes) {
    if (!g_diag.taken) return;
    g_diag.taken = 0U;
    ULONG socs = g_diag.socs;
    g_diag.socs = 0U;
    if (g_diag.info[5] < DIAG_MIN_SLEEP_MS || g_diag.logs >= DIAG_MAX_LOGS) return;
    g_diag.info[6] = wakes;
    g_diag.info[7] = ++g_diag.logs;
    ULONG v = g_diag.info[2] < DIAG_VOTES ? g_diag.info[2] : DIAG_VOTES;
    v *= sizeof(DIAG_VOTE);
    diag_save(L"RpmP1", g_diag.page, sizeof(g_diag.page));
    diag_save(L"RpmM1", g_diag.master, sizeof(g_diag.master));
    diag_save(L"RpmV0", g_diag.vote, v < DIAG_CHUNK ? v : DIAG_CHUNK);
    diag_save(L"RpmV1", (UCHAR *)g_diag.vote + DIAG_CHUNK, v > DIAG_CHUNK ? v - DIAG_CHUNK : 0U);
    diag_save(L"RpmS", g_diag.soc, socs * sizeof(g_diag.soc[0]));
    diag_save(L"RpmI", g_diag.info, sizeof(g_diag.info));
}

/* Once, from the thread, after the disk is up. */
static void diag_start(void) {
    g_diag.qcpep = diag_find_qcpep();
    if (!g_diag.qcpep) return;
    g_diag.rpm = (volatile ULONG *)MmMapIoSpaceEx(0x00290000U, 0x1000U, 0x202U /* PAGE_READONLY | PAGE_NOCACHE */);
    g_diag.msg = (volatile ULONG *)MmMapIoSpaceEx(0x00068000U, 0x4000U, 0x202U);
}

static void diag_stop(void) {
    votes_lift(0U);
    if (g_diag.rpm) MmUnmapIoSpace((PVOID)g_diag.rpm, 0x1000U);
    if (g_diag.msg) MmUnmapIoSpace((PVOID)g_diag.msg, 0x4000U);
    g_diag.rpm = g_diag.msg = 0;
    g_diag.qcpep = 0U;
}
#pragma clang attribute pop
