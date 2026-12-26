/*
 * op3_spb_s1302.inc.c — Stage-2 SpbCx (\_SB.I2C8 / BLSP2 QUP2) client for
 * OnePlus 3 Synaptics S1302 capacitive navigation keys (@ 0x20), coexisting
 * cleanly with MsNfcI2c547.dll (NXP PN548/NQ220 @ 0x28) on the same I2C bus.
 *
 * Binary-verified against retail W10M 10.0.14393.953 ARM32 SpbCx.sys (83,680 B):
 *   - IOCTL_SPB_EXECUTE_SEQUENCE = 0x00041808 (SpbCx!0x13C1E..0x13C44, METHOD_BUFFERED)
 *   - IRP_MJ_WRITE (0x04)        = direct WdfDeviceEnqueueRequest (SpbCx!0x13C06..0x13C7C)
 *   - Sequence validator (SpbCx!0x16970..0x16A90):
 *       OutputBufferLength == 0 (0x169A2)
 *       InputBufferLength >= 0x20 && (InputBufferLength - 0x0C) / 0x14 >= TransferCount
 *       Size == 0x20, Reserved == 0, TransferCount >= 1
 *   - CaptureTransferEntry (SpbCx!0x16BC4..0x16CD4):
 *       +0x00 Direction (1=FromDevice, 2=ToDevice)
 *       +0x04 DelayInUs (0)
 *       +0x08 BufferFormat (1=Simple, 3=SimpleNonPaged)
 *       +0x0C Buffer (4B ARM32 VA, non-NULL)
 *       +0x10 BufferCb (4B length, non-zero)
 *   - Resource Hub path: "\Device\RESOURCE_HUB\%08x%08x" (IdHighPart, IdLowPart)
 *
 * Safety rules:
 *   - Runs strictly at PASSIVE_LEVEL (IRP_MN_START_DEVICE & op3_fpc_thread);
 *     NEVER called from op3_poll_thread (LOW_REALTIME_PRIORITY) or under spinlocks.
 *   - NEVER maps 0x075B6000 (BLSP2 QUP2) or touches GCC_BLSP2_QUP2_I2C_CBCR.
 *   - Uses 4-byte aligned KEVENT (ULONG raw[4]) and NonPagedPool buffers inside OP3_DEV_EXT.
 *   - Cleanly dereferences FileObject on stop/remove (ObfDereferenceObject).
 */

#ifndef OP3_SPB_S1302_INC_C
#define OP3_SPB_S1302_INC_C

#define OP3_SPB_IOCTL_EXECUTE_SEQUENCE   0x00041808U
#define OP3_SPB_DIR_FROM_DEVICE          1U
#define OP3_SPB_DIR_TO_DEVICE            2U
#define OP3_SPB_BUF_FMT_SIMPLE           1U
#define OP3_SPB_BUF_FMT_SIMPLE_NONPAGED  3U

#define OP3_SPB_CM_RES_TYPE_CONNECTION   0x84U /* CmResourceTypeConnection */
#define OP3_SPB_CONN_CLASS_SERIAL        2U    /* CM_RESOURCE_CONNECTION_CLASS_SERIAL */
#define OP3_SPB_CONN_TYPE_SERIAL_I2C     1U    /* CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C */

#define OP3_SPB_MAX_OPEN_TRIES           40U

typedef struct {
    ULONG Direction;      /* +0x00: 1=FromDevice, 2=ToDevice */
    ULONG DelayInUs;      /* +0x04: 0 */
    ULONG BufferFormat;   /* +0x08: 1=Simple (or 3=SimpleNonPaged) */
    PVOID Buffer;         /* +0x0C: kernel VA (4B on ARM32) */
    ULONG BufferCb;       /* +0x10: byte count */
} OP3_SPB_TRANSFER_LIST_ENTRY;

typedef struct {
    ULONG Size;           /* +0x00: MUST be 0x20 (header 0x0C + 1*0x14 on ARM32) */
    ULONG Reserved;       /* +0x04: MUST be 0 */
    ULONG TransferCount;  /* +0x08: 2 */
    OP3_SPB_TRANSFER_LIST_ENTRY Transfers[2];
} OP3_SPB_TRANSFER_LIST_2;

/* Host 64-bit unit tests have 8-byte pointers; enforce exact ARM32 sizes on 32-bit targets. */
#if defined(__arm__) || defined(__thumb__) || (defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 4)
_Static_assert(sizeof(OP3_SPB_TRANSFER_LIST_ENTRY) == 0x14U, "ARM32 SPB entry must be 20 B");
_Static_assert(__builtin_offsetof(OP3_SPB_TRANSFER_LIST_ENTRY, Direction) == 0x00U, "Direction +0x00");
_Static_assert(__builtin_offsetof(OP3_SPB_TRANSFER_LIST_ENTRY, DelayInUs) == 0x04U, "DelayInUs +0x04");
_Static_assert(__builtin_offsetof(OP3_SPB_TRANSFER_LIST_ENTRY, BufferFormat) == 0x08U, "BufferFormat +0x08");
_Static_assert(__builtin_offsetof(OP3_SPB_TRANSFER_LIST_ENTRY, Buffer) == 0x0CU, "Buffer +0x0C");
_Static_assert(__builtin_offsetof(OP3_SPB_TRANSFER_LIST_ENTRY, BufferCb) == 0x10U, "BufferCb +0x10");
_Static_assert(sizeof(OP3_SPB_TRANSFER_LIST_2) == 0x34U, "ARM32 SPB 2-entry list must be 52 B");
_Static_assert(__builtin_offsetof(OP3_SPB_TRANSFER_LIST_2, Transfers) == 0x0CU, "Transfers +0x0C");
#endif

#define OP3_SPB_TRANSFER_LIST_BASE_SIZE \
    ((ULONG)(sizeof(OP3_SPB_TRANSFER_LIST_2) - sizeof(OP3_SPB_TRANSFER_LIST_ENTRY)))
#if defined(__arm__) || defined(__thumb__) || (defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 4)
_Static_assert(OP3_SPB_TRANSFER_LIST_BASE_SIZE == 0x20U, "SPB_TRANSFER_LIST.Size must be 0x20 on ARM32");
#endif

#ifndef OP3_SPB_LOG_DWORD
#define OP3_SPB_LOG_DWORD(name, val) reg_log_dword((name), (val))
#endif

typedef struct {
    ULONG                   id_low;
    ULONG                   id_high;
    PVOID                   fo;
    DEVICE_OBJECT          *dev;
    UCHAR                   has_conn;
    UCHAR                   open_ok;
    UCHAR                   inited;
    UCHAR                   gave_up;
    ULONG                   open_tries;
    ULONG                   tick;
    ULONG                   open_rc;
    ULONG                   last_rc;
    ULONG                   tx_ok;
    ULONG                   tx_err;
    UCHAR                   tx_buf[4];   /* NonPagedPool inside OP3_DEV_EXT */
    UCHAR                   rx_buf[8];   /* NonPagedPool inside OP3_DEV_EXT */
    OP3_SPB_TRANSFER_LIST_2 seq;         /* NonPagedPool inside OP3_DEV_EXT */
} OP3_SPB_S1302_CTX;

/* Exact WDK RESOURCE_HUB_CREATE_PATH_FROM_ID formatter without CRT swprintf:
 * produces L"\\Device\\RESOURCE_HUB\\%08x%08x" using (id_high, id_low). */
static void op3_spb_format_reshub_path(WCHAR out[40], ULONG id_high, ULONG id_low) {
    static const WCHAR prefix[] = L"\\Device\\RESOURCE_HUB\\";
    static const WCHAR hex[16] = {
        L'0', L'1', L'2', L'3', L'4', L'5', L'6', L'7',
        L'8', L'9', L'a', L'b', L'c', L'd', L'e', L'f'
    };
    ULONG pos = 0U;
    while (prefix[pos] != 0U) {
        out[pos] = prefix[pos];
        pos++;
    }
    for (int shift = 28; shift >= 0; shift -= 4) {
        out[pos++] = hex[(id_high >> (ULONG)shift) & 0xFU];
    }
    for (int shift = 28; shift >= 0; shift -= 4) {
        out[pos++] = hex[(id_low >> (ULONG)shift) & 0xFU];
    }
    out[pos] = 0U;
}

static __attribute__((noinline)) void op3_spb_s1302_close(OP3_SPB_S1302_CTX *ctx) {
    if (!ctx) return;
    if (ctx->fo) {
        ObfDereferenceObject(ctx->fo);
        ctx->fo = 0;
    }
    ctx->dev = 0;
    ctx->open_ok = 0U;
    ctx->inited = 0U;
}

static __attribute__((noinline)) NTSTATUS op3_spb_s1302_open(OP3_SPB_S1302_CTX *ctx) {
    if (!ctx || !ctx->has_conn) return STATUS_DEVICE_NOT_CONNECTED;
    if (ctx->open_ok && ctx->fo && ctx->dev) return STATUS_SUCCESS;

    WCHAR path[40];
    op3_spb_format_reshub_path(path, ctx->id_high, ctx->id_low);
    UNICODE_STRING u;
    RtlInitUnicodeString(&u, path);

    PVOID fo = 0;
    DEVICE_OBJECT *dev = 0;
    NTSTATUS st = IoGetDeviceObjectPointer(&u, FILE_READ_DATA_WRITE_DATA, &fo, &dev);
    ctx->open_rc = (ULONG)st;
    OP3_SPB_LOG_DWORD(L"S1302SpbOpenRc", (ULONG)st);
    if (!NT_SUCCESS(st) || !fo || !dev) {
        if (fo) ObfDereferenceObject(fo);
        return NT_SUCCESS(st) ? STATUS_INSUFFICIENT_RESOURCES : st;
    }
    ctx->fo = fo;
    ctx->dev = dev;
    ctx->open_ok = 1U;
    return STATUS_SUCCESS;
}

/* The IRP is freed by a special kernel APC in this very thread, which then sets the event. With those
 * APCs held off, "event not set" proves the IRP still exists, so it can be cancelled safely. */
static __attribute__((noinline, minsize)) void op3_spb_wait(IRP *irp, KEVENT *ev, LONGLONG *to) {
    if (KeWaitForSingleObject(ev, 0, 0, 0, to) != (NTSTATUS)0x00000102L) return;
    KeEnterGuardedRegion();
    if (!KeReadStateEvent(ev)) IoCancelIrp(irp);
    KeLeaveGuardedRegion();
    KeWaitForSingleObject(ev, 0, 0, 0, 0);
}

/* Single 2-byte I2C register write via SpbCx IRP_MJ_WRITE (PASSIVE_LEVEL only). */
static __attribute__((noinline)) int op3_spb_s1302_write_reg(OP3_SPB_S1302_CTX *ctx, UCHAR reg, UCHAR val) {
    if (!ctx || !ctx->open_ok || !ctx->dev || !ctx->fo) return -10;
    ctx->tx_buf[0] = reg;
    ctx->tx_buf[1] = val;

    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    LONGLONG zero_off = 0LL;
    KeInitializeEvent(&ev, 0 /* NotificationEvent */, 0);
    iosb.Status = STATUS_SUCCESS;
    iosb.Information = 0U;

    IRP *irp = IoBuildSynchronousFsdRequest(
        IRP_MJ_WRITE, ctx->dev,
        ctx->tx_buf, 2U, &zero_off, &ev, &iosb);
    if (!irp) {
        ctx->tx_err++;
        return -11;
    }
    (irp->CurrentStackLocation - 1)->FileObject = ctx->fo;
    NTSTATUS st = IofCallDriver(ctx->dev, irp);
    if (st == STATUS_PENDING) {
        LONGLONG to = -5000000LL; /* 500 ms cancel-safe SPB timeout */
        op3_spb_wait(irp, &ev, &to);
        st = iosb.Status;
    }
    ctx->last_rc = (ULONG)st;
    if (!NT_SUCCESS(st) || iosb.Information < 2U) {
        ctx->tx_err++;
        return -12;
    }
    ctx->tx_ok++;
    return 0;
}

/* Atomic 2-transfer repeated-START I2C register read via IOCTL_SPB_EXECUTE_SEQUENCE
 * (0x00041808, OutputBufferLength == 0, PASSIVE_LEVEL only). */
static __attribute__((noinline)) int op3_spb_s1302_read_reg(OP3_SPB_S1302_CTX *ctx, UCHAR reg, UCHAR *out, ULONG len) {
    if (!ctx || !ctx->open_ok || !ctx->dev || !ctx->fo) return -20;
    if (!out || len == 0U || len > (ULONG)sizeof(ctx->rx_buf)) return -21;

    ctx->tx_buf[0] = reg;
    for (ULONG i = 0; i < len; ++i) ctx->rx_buf[i] = 0U;

    ctx->seq.Size = OP3_SPB_TRANSFER_LIST_BASE_SIZE; /* 0x20 on ARM32 */
    ctx->seq.Reserved = 0U;
    ctx->seq.TransferCount = 2U;
    ctx->seq.Transfers[0].Direction = OP3_SPB_DIR_TO_DEVICE;
    ctx->seq.Transfers[0].DelayInUs = 0U;
    ctx->seq.Transfers[0].BufferFormat = OP3_SPB_BUF_FMT_SIMPLE;
    ctx->seq.Transfers[0].Buffer = &ctx->tx_buf[0];
    ctx->seq.Transfers[0].BufferCb = 1U;
    ctx->seq.Transfers[1].Direction = OP3_SPB_DIR_FROM_DEVICE;
    ctx->seq.Transfers[1].DelayInUs = 0U;
    ctx->seq.Transfers[1].BufferFormat = OP3_SPB_BUF_FMT_SIMPLE;
    ctx->seq.Transfers[1].Buffer = &ctx->rx_buf[0];
    ctx->seq.Transfers[1].BufferCb = len;

    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    KeInitializeEvent(&ev, 0 /* NotificationEvent */, 0);
    iosb.Status = STATUS_SUCCESS;
    iosb.Information = 0U;

    IRP *irp = IoBuildDeviceIoControlRequest(
        OP3_SPB_IOCTL_EXECUTE_SEQUENCE, ctx->dev,
        &ctx->seq, (ULONG)sizeof(ctx->seq),
        0, 0U /* OutputBufferLength MUST be 0 per SpbCx!0x169A2 */,
        0 /* IRP_MJ_DEVICE_CONTROL */,
        &ev, &iosb);
    if (!irp) {
        ctx->tx_err++;
        return -22;
    }
    (irp->CurrentStackLocation - 1)->FileObject = ctx->fo;
    NTSTATUS st = IofCallDriver(ctx->dev, irp);
    if (st == STATUS_PENDING) {
        LONGLONG to = -5000000LL; /* 500 ms cancel-safe SPB timeout */
        op3_spb_wait(irp, &ev, &to);
        st = iosb.Status;
    }
    ctx->last_rc = (ULONG)st;
    if (!NT_SUCCESS(st) || iosb.Information < (1U + len)) {
        ctx->tx_err++;
        return -23;
    }
    for (ULONG i = 0; i < len; ++i) out[i] = ctx->rx_buf[i];
    ctx->tx_ok++;
    return 0;
}

static int op3_spb_s1302_configure(OP3_SPB_S1302_CTX *ctx, UCHAR f01_ctrl, UCHAR f01_data, UCHAR status[2]) {
    if (op3_spb_s1302_write_reg(ctx, f01_ctrl, 0x80U) != 0 ||
        op3_spb_s1302_write_reg(ctx, (UCHAR)(f01_ctrl + 1U), 0x7FU) != 0) {
        return -1;
    }
    return op3_spb_s1302_read_reg(ctx, f01_data, status, 2U);
}

static int op3_spb_s1302_set_sleep(OP3_SPB_S1302_CTX *ctx, UCHAR f01_ctrl, UCHAR f01_data, BOOLEAN sleep) {
    if (!ctx || !ctx->open_ok) return -1;
    if (op3_spb_s1302_write_reg(ctx, 0xFFU, 0x00U) != 0) return -1;
    if (sleep) {
        (void)op3_spb_s1302_write_reg(ctx, (UCHAR)(f01_ctrl + 1U), 0x00U);
        return op3_spb_s1302_write_reg(ctx, f01_ctrl, 0x81U /* Configured | SensorSleep */);
    }
    UCHAR st[2] = { 0, 0 };
    return op3_spb_s1302_configure(ctx, f01_ctrl, f01_data, st);
}

static int op3_spb_s1302_init_chip(OP3_SPB_S1302_CTX *ctx, UCHAR *f01_ctrl_out, UCHAR *f01_data_out) {
    if (!ctx || !ctx->open_ok) return -1;
    if (op3_spb_s1302_write_reg(ctx, 0xFFU, 0x00U) != 0) return -1;

    UCHAR f01[6];
    if (op3_spb_s1302_read_reg(ctx, 0xE3U, f01, (ULONG)sizeof(f01)) != 0 || f01[5] != 0x01U) {
        return -2;
    }
    UCHAR ctrl = f01[2];
    UCHAR data = f01[3];
    UCHAR status[2];
    if (op3_spb_s1302_configure(ctx, ctrl, data, status) != 0) return -3;

    if (f01_ctrl_out) *f01_ctrl_out = ctrl;
    if (f01_data_out) *f01_data_out = data;
    ctx->inited = 1U;
    return 0;
}

static int op3_spb_s1302_read_keys(OP3_SPB_S1302_CTX *ctx, UCHAR f01_ctrl, UCHAR f01_data, UCHAR *keys_out) {
    if (!ctx || !ctx->inited || !keys_out) return -1;
    UCHAR status[2];
    if (op3_spb_s1302_write_reg(ctx, 0xFFU, 0x00U) != 0 ||
        op3_spb_s1302_read_reg(ctx, f01_data, status, (ULONG)sizeof(status)) != 0) {
        return -1;
    }
    if ((status[0] & 0x80U) != 0U &&
        op3_spb_s1302_configure(ctx, f01_ctrl, f01_data, status) != 0) {
        return -1;
    }
    if (op3_spb_s1302_write_reg(ctx, 0xFFU, 0x02U) != 0) return -1;
    int result = op3_spb_s1302_read_reg(ctx, 0x00U, keys_out, 1U);
    if (op3_spb_s1302_write_reg(ctx, 0xFFU, 0x00U) != 0) return -1;
    return result;
}

#endif /* OP3_SPB_S1302_INC_C */
