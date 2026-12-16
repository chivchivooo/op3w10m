/*
 * test_spb_slider.c — Host Clang unit tests (-O2 -fshort-wchar -Wall -Wextra -Werror)
 * verifying:
 *   1. op3_spb_s1302.inc.c: RESOURCE_HUB path formatting, SpbCx.sys binary-verified
 *      IRP_MJ_WRITE + IOCTL_SPB_EXECUTE_SEQUENCE (0x00041808) invariants, S1302 RMI4
 *      init/PDT/key-read/reset-recovery, error propagation, and FileObject lifecycle.
 *   2. op3_slider_mute.inc.c: Edge-only Alert Slider Consumer Mute (0x0C:0xE2) logic —
 *      NEVER fires on boot (in Silent/Priority/Ring), fires ONLY on live physical
 *      transitions into/out of Silent (OP3_SLIDER_POS_MUTE == 1), ignores Priority<->Ring
 *      and transient UNKNOWN/UNCONFIGURED states, handles 60 ms release timing & HID
 *      ring backpressure retries cleanly.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int32_t  NTSTATUS;
typedef uint8_t  BOOLEAN;
typedef uint8_t  UCHAR;
typedef uint16_t USHORT;
typedef uint16_t WCHAR;
typedef uint32_t ULONG;
typedef uint64_t ULONGLONG;
typedef int64_t  LONGLONG;
typedef void    *PVOID;

#define STATUS_SUCCESS                ((NTSTATUS)0x00000000L)
#define STATUS_PENDING                ((NTSTATUS)0x00000103L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#define STATUS_DEVICE_NOT_CONNECTED   ((NTSTATUS)0xC000009DL)
#define STATUS_OBJECT_NAME_NOT_FOUND  ((NTSTATUS)0xC0000034L)
#define STATUS_UNSUCCESSFUL           ((NTSTATUS)0xC0000001L)
#define NT_SUCCESS(s)                 ((NTSTATUS)(s) >= 0)

#define IRP_MJ_WRITE                  0x04U
#define FILE_READ_DATA_WRITE_DATA     0x0012019FU

#define OP3_SLIDER_POS_UNKNOWN        0U
#define OP3_SLIDER_POS_MUTE           1U
#define OP3_SLIDER_POS_DND            2U
#define OP3_SLIDER_POS_NORMAL         3U
#define OP3_SLIDER_POS_UNCONFIGURED   4U

typedef struct { USHORT Length; USHORT MaximumLength; WCHAR *Buffer; } UNICODE_STRING;
typedef struct { NTSTATUS Status; ULONG Information; } IO_STATUS_BLOCK;
typedef struct { ULONG raw[4]; } KEVENT;
typedef struct _DEVICE_OBJECT { ULONG tag; } DEVICE_OBJECT;
typedef struct _IO_STACK_LOCATION { PVOID FileObject; } IO_STACK_LOCATION;
typedef struct _IRP {
    ULONG              kind;      /* 1=write, 2=ioctl */
    ULONG              ioctl;
    PVOID              in_buf;
    ULONG              in_len;
    PVOID              out_buf;
    ULONG              out_len;
    BOOLEAN            internal;
    KEVENT            *ev;
    IO_STATUS_BLOCK   *iosb;
    IO_STACK_LOCATION  stack[2];
    IO_STACK_LOCATION *CurrentStackLocation;
} IRP;

/* ---- Mock WDM / SpbCx + Virtual S1302 chip ---- */
static DEVICE_OBJECT g_mock_spb_dev = { 0x53504238U };
static ULONG         g_mock_spb_fo_obj = 0xF00DF00DU;
static int           g_mock_fo_refs = 0;
static NTSTATUS      g_mock_open_status = STATUS_SUCCESS;
static WCHAR         g_mock_last_path[64];
static IRP           g_mock_irp;
static ULONG         g_mock_writes = 0;
static ULONG         g_mock_seqs = 0;
static BOOLEAN       g_mock_force_io_fail = 0;
static BOOLEAN       g_mock_return_pending = 1;

/* Virtual Synaptics S1302 register model */
static UCHAR g_s1302_page = 0xFF;
static UCHAR g_s1302_f01_ctrl0 = 0x00;
static UCHAR g_s1302_f01_ctrl1 = 0x00;
static UCHAR g_s1302_f01_status0 = 0x00;
static UCHAR g_s1302_f1a_keys = 0x00;
static ULONG g_s1302_reconfig_count = 0;

static void RtlInitUnicodeString(UNICODE_STRING *u, const WCHAR *s) {
    ULONG n = 0;
    while (s[n] != 0) n++;
    u->Length = (USHORT)(n * sizeof(WCHAR));
    u->MaximumLength = (USHORT)((n + 1U) * sizeof(WCHAR));
    u->Buffer = (WCHAR *)s;
}

static void KeInitializeEvent(KEVENT *ev, ULONG type, BOOLEAN state) {
    (void)type; (void)state;
    assert(((uintptr_t)ev & 3U) == 0U);
    memset(ev, 0, sizeof(*ev));
}

static NTSTATUS KeWaitForSingleObject(PVOID obj, ULONG r, UCHAR m, BOOLEAN a, LONGLONG *t) {
    (void)obj; (void)r; (void)m; (void)a; (void)t;
    return STATUS_SUCCESS;
}

static void ObfDereferenceObject(PVOID obj) {
    assert(obj == &g_mock_spb_fo_obj);
    assert(g_mock_fo_refs > 0);
    g_mock_fo_refs--;
}

static NTSTATUS IoGetDeviceObjectPointer(UNICODE_STRING *name, ULONG access, PVOID *fo, DEVICE_OBJECT **dev) {
    assert(access == FILE_READ_DATA_WRITE_DATA);
    memset(g_mock_last_path, 0, sizeof(g_mock_last_path));
    ULONG chars = name->Length / sizeof(WCHAR);
    assert(chars < 63U);
    memcpy(g_mock_last_path, name->Buffer, name->Length);
    if (!NT_SUCCESS(g_mock_open_status)) {
        *fo = 0;
        *dev = 0;
        return g_mock_open_status;
    }
    g_mock_fo_refs++;
    *fo = &g_mock_spb_fo_obj;
    *dev = &g_mock_spb_dev;
    return STATUS_SUCCESS;
}

static IRP *IoBuildSynchronousFsdRequest(ULONG maj, DEVICE_OBJECT *dev, PVOID buf, ULONG len,
                                         LONGLONG *off, KEVENT *ev, IO_STATUS_BLOCK *iosb) {
    assert(maj == IRP_MJ_WRITE);
    assert(dev == &g_mock_spb_dev);
    assert(off != 0 && *off == 0LL);
    memset(&g_mock_irp, 0, sizeof(g_mock_irp));
    g_mock_irp.kind = 1U;
    g_mock_irp.in_buf = buf;
    g_mock_irp.in_len = len;
    g_mock_irp.ev = ev;
    g_mock_irp.iosb = iosb;
    g_mock_irp.CurrentStackLocation = &g_mock_irp.stack[1];
    return &g_mock_irp;
}

static IRP *IoBuildDeviceIoControlRequest(ULONG code, DEVICE_OBJECT *dev, PVOID in_buf, ULONG in_len,
                                          PVOID out_buf, ULONG out_len, BOOLEAN internal,
                                          KEVENT *ev, IO_STATUS_BLOCK *iosb) {
    assert(dev == &g_mock_spb_dev);
    memset(&g_mock_irp, 0, sizeof(g_mock_irp));
    g_mock_irp.kind = 2U;
    g_mock_irp.ioctl = code;
    g_mock_irp.in_buf = in_buf;
    g_mock_irp.in_len = in_len;
    g_mock_irp.out_buf = out_buf;
    g_mock_irp.out_len = out_len;
    g_mock_irp.internal = internal;
    g_mock_irp.ev = ev;
    g_mock_irp.iosb = iosb;
    g_mock_irp.CurrentStackLocation = &g_mock_irp.stack[1];
    return &g_mock_irp;
}

static void reg_log_dword(const WCHAR *name, ULONG val) {
    (void)name; (void)val;
}

static NTSTATUS IofCallDriver(DEVICE_OBJECT *dev, IRP *irp);

#include "op3_spb_s1302.inc.c"
#include "op3_slider_mute.inc.c"

static NTSTATUS IofCallDriver(DEVICE_OBJECT *dev, IRP *irp) {
    assert(dev == &g_mock_spb_dev);
    /* SpbCx requires next stack location FileObject == target WDFFILEOBJECT */
    assert((irp->CurrentStackLocation - 1)->FileObject == &g_mock_spb_fo_obj);

    if (g_mock_force_io_fail) {
        irp->iosb->Status = STATUS_UNSUCCESSFUL;
        irp->iosb->Information = 0U;
        return g_mock_return_pending ? STATUS_PENDING : STATUS_UNSUCCESSFUL;
    }

    if (irp->kind == 1U) {
        /* IRP_MJ_WRITE (2-byte S1302 register write) */
        g_mock_writes++;
        assert(irp->in_len == 2U);
        const UCHAR *b = (const UCHAR *)irp->in_buf;
        if (b[0] == 0xFFU) {
            g_s1302_page = b[1];
        } else if (g_s1302_page == 0x00U && b[0] == 0x10U) {
            g_s1302_f01_ctrl0 = b[1];
            if (b[1] == 0x80U) {
                g_s1302_f01_status0 &= (UCHAR)~0x80U;
                g_s1302_reconfig_count++;
            }
        } else if (g_s1302_page == 0x00U && b[0] == 0x11U) {
            g_s1302_f01_ctrl1 = b[1];
        }
        irp->iosb->Status = STATUS_SUCCESS;
        irp->iosb->Information = 2U;
        return g_mock_return_pending ? STATUS_PENDING : STATUS_SUCCESS;
    }

    /* IOCTL_SPB_EXECUTE_SEQUENCE — enforce EVERY binary-verified SpbCx.sys invariant! */
    g_mock_seqs++;
    assert(irp->kind == 2U);
    assert(irp->ioctl == 0x00041808U);
    assert(irp->internal == 0U);
    assert(irp->out_buf == 0 && irp->out_len == 0U); /* SpbCx!0x169A2 */
    assert(irp->in_len == sizeof(OP3_SPB_TRANSFER_LIST_2));

    const OP3_SPB_TRANSFER_LIST_2 *tl = (const OP3_SPB_TRANSFER_LIST_2 *)irp->in_buf;
    assert(tl->Size == OP3_SPB_TRANSFER_LIST_BASE_SIZE); /* 0x20 on ARM32 */
    assert(tl->Reserved == 0U);
    assert(tl->TransferCount == 2U);
    assert(tl->Transfers[0].Direction == OP3_SPB_DIR_TO_DEVICE);
    assert(tl->Transfers[0].DelayInUs == 0U);
    assert(tl->Transfers[0].BufferFormat == OP3_SPB_BUF_FMT_SIMPLE);
    assert(tl->Transfers[0].Buffer != 0 && tl->Transfers[0].BufferCb == 1U);
    assert(tl->Transfers[1].Direction == OP3_SPB_DIR_FROM_DEVICE);
    assert(tl->Transfers[1].DelayInUs == 0U);
    assert(tl->Transfers[1].BufferFormat == OP3_SPB_BUF_FMT_SIMPLE);
    assert(tl->Transfers[1].Buffer != 0 && tl->Transfers[1].BufferCb > 0U);

    UCHAR reg = *(const UCHAR *)tl->Transfers[0].Buffer;
    UCHAR *dst = (UCHAR *)tl->Transfers[1].Buffer;
    ULONG rlen = tl->Transfers[1].BufferCb;
    memset(dst, 0, rlen);

    if (g_s1302_page == 0x00U && reg == 0xE3U && rlen == 6U) {
        /* F01 PDT entry: query=0x30, cmd=0x20, ctrl=0x10, data=0x06, irq=1, fn=0x01 */
        dst[0] = 0x30U; dst[1] = 0x20U; dst[2] = 0x10U;
        dst[3] = 0x06U; dst[4] = 0x01U; dst[5] = 0x01U;
    } else if (g_s1302_page == 0x00U && reg == 0x06U && rlen == 2U) {
        dst[0] = g_s1302_f01_status0;
        dst[1] = 0x04U;
    } else if (g_s1302_page == 0x02U && reg == 0x00U && rlen == 1U) {
        dst[0] = g_s1302_f1a_keys;
    }
    irp->iosb->Status = STATUS_SUCCESS;
    irp->iosb->Information = 1U + rlen;
    return g_mock_return_pending ? STATUS_PENDING : STATUS_SUCCESS;
}

static void assert_wstr_eq(const WCHAR *a, const char *ascii) {
    ULONG i = 0;
    for (; ascii[i] != '\0'; ++i) {
        assert(a[i] == (WCHAR)(unsigned char)ascii[i]);
    }
    assert(a[i] == 0U);
}

static void test_reshub_path_format(void) {
    /* Exact WDK wdm.h & live Run 135 OP3T0001 BootConfig (Type=0x84, u[0]=0x00000102, IdLow=0x0b) */
    assert(OP3_SPB_CM_RES_TYPE_CONNECTION == 0x84U);
    assert(OP3_SPB_CONN_CLASS_SERIAL == 2U);
    assert(OP3_SPB_CONN_TYPE_SERIAL_I2C == 1U);
    const UCHAR live_r135_desc[16] = {
        0x84U, 0x01U, 0x00U, 0x00U, /* Type=0x84 */
        0x02U, 0x01U, 0x00U, 0x00U, /* u[0]=0x00000102 -> Class=2 (SERIAL), Type=1 (I2C) */
        0x0BU, 0x00U, 0x00U, 0x00U, /* IdLowPart=0x0000000B */
        0x00U, 0x00U, 0x00U, 0x00U  /* IdHighPart=0x00000000 */
    };
    assert(live_r135_desc[0] == OP3_SPB_CM_RES_TYPE_CONNECTION);
    assert(live_r135_desc[4] == OP3_SPB_CONN_CLASS_SERIAL);
    assert(live_r135_desc[5] == OP3_SPB_CONN_TYPE_SERIAL_I2C);

    WCHAR p[40];
    op3_spb_format_reshub_path(p, 0x00000000U, 0x0000000BU);
    assert_wstr_eq(p, "\\Device\\RESOURCE_HUB\\000000000000000b");
    op3_spb_format_reshub_path(p, 0x00000000U, 0x00000001U);
    assert_wstr_eq(p, "\\Device\\RESOURCE_HUB\\0000000000000001");
    op3_spb_format_reshub_path(p, 0x0123ABCDU, 0x89EF0042U);
    assert_wstr_eq(p, "\\Device\\RESOURCE_HUB\\0123abcd89ef0042");
    printf("[PASS] test_reshub_path_format (incl. live Run 135 Class=2/Type=1 desc)\n");
}

static void test_spb_s1302_lifecycle_and_io(void) {
    OP3_SPB_S1302_CTX ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.has_conn = 1U;
    ctx.id_high = 0x00000000U;
    ctx.id_low = 0x00000007U;

    /* 1. Transient open failure leaves zero refcount leak */
    g_mock_open_status = STATUS_OBJECT_NAME_NOT_FOUND;
    assert(op3_spb_s1302_open(&ctx) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(ctx.open_ok == 0U && g_mock_fo_refs == 0);
    assert_wstr_eq(g_mock_last_path, "\\Device\\RESOURCE_HUB\\0000000000000007");

    /* 2. Open succeeds + idempotent second open doesn't leak refcount */
    g_mock_open_status = STATUS_SUCCESS;
    assert(op3_spb_s1302_open(&ctx) == STATUS_SUCCESS);
    assert(ctx.open_ok == 1U && g_mock_fo_refs == 1);
    assert(op3_spb_s1302_open(&ctx) == STATUS_SUCCESS);
    assert(g_mock_fo_refs == 1);

    /* 3. Chip init parses F01 PDT + configures ctrl0=0x80, ctrl1=0x7F */
    UCHAR ctrl = 0, data = 0;
    g_s1302_reconfig_count = 0;
    assert(op3_spb_s1302_init_chip(&ctx, &ctrl, &data) == 0);
    assert(ctx.inited == 1U && ctrl == 0x10U && data == 0x06U);
    assert(g_s1302_f01_ctrl0 == 0x80U && g_s1302_f01_ctrl1 == 0x7FU);
    assert(g_s1302_reconfig_count == 1U);

    /* 4. Read Back (bit 0) and Search (bit 1) keys cleanly + page returns to 0 */
    UCHAR keys = 0;
    g_s1302_f1a_keys = 0x01U; /* Back */
    assert(op3_spb_s1302_read_keys(&ctx, ctrl, data, &keys) == 0);
    assert(keys == 0x01U && g_s1302_page == 0x00U);

    g_s1302_f1a_keys = 0x02U; /* Search */
    assert(op3_spb_s1302_read_keys(&ctx, ctrl, data, &keys) == 0);
    assert(keys == 0x02U && g_s1302_page == 0x00U);

    /* 5. S1302 reset bit (status[0] & 0x80) triggers automatic SPB reconfigure */
    g_s1302_f01_status0 = 0x80U;
    g_s1302_f1a_keys = 0x03U;
    assert(op3_spb_s1302_read_keys(&ctx, ctrl, data, &keys) == 0);
    assert(keys == 0x03U && g_s1302_reconfig_count == 2U && (g_s1302_f01_status0 & 0x80U) == 0U);

    /* 6. I/O failure propagates cleanly without crashing */
    g_mock_force_io_fail = 1U;
    assert(op3_spb_s1302_read_keys(&ctx, ctrl, data, &keys) != 0);
    g_mock_force_io_fail = 0U;

    /* 7. Close releases FileObject cleanly */
    op3_spb_s1302_close(&ctx);
    assert(ctx.open_ok == 0U && ctx.inited == 0U && ctx.fo == 0 && ctx.dev == 0);
    assert(g_mock_fo_refs == 0);
    assert(g_mock_writes > 0U && g_mock_seqs > 0U);
    printf("[PASS] test_spb_s1302_lifecycle_and_io (writes=%u, seqs=%u)\n", g_mock_writes, g_mock_seqs);
}

static void test_slider_mute_never_fires_on_boot(void) {
    UCHAR boot_positions[3] = { OP3_SLIDER_POS_MUTE, OP3_SLIDER_POS_DND, OP3_SLIDER_POS_NORMAL };
    for (int i = 0; i < 3; ++i) {
        OP3_SLIDER_MUTE_CTX m;
        memset(&m, 0, sizeof(m));
        /* Pre-commit or invalid samples never prime or fire */
        assert(op3_slider_mute_on_pos(&m, 0U, boot_positions[i]) == 0U);
        assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_UNKNOWN) == 0U);
        assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_UNCONFIGURED) == 0U);
        assert(m.primed == 0U);
        /* First valid committed boot position primes WITHOUT firing mute! */
        assert(op3_slider_mute_on_pos(&m, 1U, boot_positions[i]) == 0U);
        assert(m.primed == 1U && m.last_valid_pos == boot_positions[i]);
        /* Repeated polls at same position never fire */
        assert(op3_slider_mute_on_pos(&m, 1U, boot_positions[i]) == 0U);
    }
    printf("[PASS] test_slider_mute_never_fires_on_boot (Silent/Priority/Ring)\n");
}

static void test_slider_mute_edges_and_timing(void) {
    OP3_SLIDER_MUTE_CTX m;
    memset(&m, 0, sizeof(m));

    /* Boot in Priority (2, exact live Run 121-130 phone state) -> NO mute */
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_DND) == 0U);

    /* Priority (2) <-> Ring (3): NEVER fires mute */
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_NORMAL) == 0U);
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_DND) == 0U);
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_UNKNOWN) == 0U);
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_NORMAL) == 0U);

    /* Ring (3) -> Silent (1): MUST fire 1 edge mute pulse */
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_MUTE) == 1U);
    /* Staying in Silent (1) or mid-slide glitch does NOT re-fire */
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_UNKNOWN) == 0U);
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_MUTE) == 0U);

    /* Silent (1) -> Priority (2): MUST fire 1 edge mute pulse (toggle unmute) */
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_DND) == 1U);

    /* Priority (2) -> Silent (1): fires; Silent (1) -> Ring (3): fires */
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_MUTE) == 1U);
    assert(op3_slider_mute_on_pos(&m, 1U, OP3_SLIDER_POS_NORMAL) == 1U);

    /* Pulse timing + HID ring backpressure retry */
    UCHAR val = 0xFFU;
    ULONGLONG t = 10000000ULL;
    assert(op3_slider_mute_next_report(&m, t, 0U, &val) == 0U);

    /* Press fails due to full HID ring -> retry preserves press without starting timer */
    assert(op3_slider_mute_next_report(&m, t, 1U, &val) == 1U && val == 1U);
    assert(op3_slider_mute_commit(&m, t, val, 0U) == 0U);
    assert(m.retry == 1U && m.down == 0U);

    /* Retry succeeds at t + 10000 -> starts 60 ms hold */
    t += 10000ULL;
    assert(op3_slider_mute_next_report(&m, t, 0U, &val) == 1U && val == 1U);
    assert(op3_slider_mute_commit(&m, t, val, 1U) == 0U);
    assert(m.retry == 0U && m.down == 1U);

    /* Before 60 ms elapsed -> nothing emitted */
    assert(op3_slider_mute_next_report(&m, t + 599999ULL, 0U, &val) == 0U);

    /* At 60 ms -> release emitted; simulate backpressure on release, then retry succeeds */
    t += OP3_SLIDER_MUTE_HOLD_100NS;
    assert(op3_slider_mute_next_report(&m, t, 0U, &val) == 1U && val == 0U);
    assert(op3_slider_mute_commit(&m, t, val, 0U) == 0U);
    assert(m.retry == 1U && m.down == 1U && m.pulses_emitted == 0U);

    assert(op3_slider_mute_next_report(&m, t + 5000ULL, 0U, &val) == 1U && val == 0U);
    assert(op3_slider_mute_commit(&m, t + 5000ULL, val, 1U) == 1U);
    assert(m.retry == 0U && m.down == 0U && m.pulses_emitted == 1U);
    printf("[PASS] test_slider_mute_edges_and_timing\n");
}

int main(void) {
    test_reshub_path_format();
    test_spb_s1302_lifecycle_and_io();
    test_slider_mute_never_fires_on_boot();
    test_slider_mute_edges_and_timing();
    printf("PASS: test_spb_slider (all 4 test suites passed)\n");
    return 0;
}
