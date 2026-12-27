/*
 * op3fpcwbdi.sys — Stage-2 Native ARM32 Windows 10 Mobile WDM WBDI & QcTrEE
 * Fingerprint Driver for OnePlus 3 (MSM8996 / FPC1020-1245 / QSEE fpctzapp.mbn).
 *
 * Stage-2 Capabilities:
 *   - Supports BOTH ACPI\OP3F1020 (live DSDT Device FPNT) and ROOT\OP3FPC\0000.
 *   - Publishes GUID_DEVINTERFACE_BIOMETRIC_READER for WbioSrvc + unmodified
 *     WHQL-signed HP FpcSensorAdapter.dll / FpcEngineAdapter.dll / WinBioStorageAdapter.DLL.
 *   - Full WBDI IOCTL suite (0x00440004..0x00440024) including cancellable async
 *     IOCTL_BIOMETRIC_CAPTURE_DATA (0x00440014) driven by OP3 cmd 0x0A polling.
 *   - Complete IOCTL 0x00442014 HP FPC TZ Bridge <-> OP3 QSEE fpctzapp.mbn translator:
 *       * Target 9 (0x01/0x02/0x03): lifecycle attach/detach/telemetry
 *       * Target 1 (0x00/0x01/0x02/0x03/0x04/0x0A): Enroll (with zero-key tz.img HAT
 *         handshake cmd 0x27 -> HMAC-SHA256 -> cmd 0x26), Identify, Update, Clear
 *       * Target 4 (0x09/0x0B/0x0C): chunked 0xFFF8 B secure.db save/load via
 *         MmAllocateContiguousMemorySpecifyCache(..., MmNonCached) QSEE shared buffer
 *       * Target 10 (0x00/0x01/0x02/0x03/0x04): template export/load + Windows Hello
 *         PCP_HMAC_AUTH_SIGNATURE CreateKey / IdentifyFeatureSetSecure
 *   - Retains Stage-1 vendor probe/proxy IOCTLs (0x00442040, 0x00442044).
 *
 * Safe Coexistence with op3touch.sys Center Home Button:
 *   - Checks TLMM GPIO 14 (1V8_EN) before touching power/reset: if bootshim32
 *     already drove GPIO 14 HIGH for op3touch.sys, leaves GPIO 14/86 untouched.
 *   - Defers initial QcTrEE probe by 3.0 s after START_DEVICE.
 *   - Pins ALL QcTrEE IOCTL_TR_EXECUTE_FUNCTION (0x00568004) SMC calls to CPU0
 *     and serializes them via an internal synchronization mutex event.
 *   - Re-arms OP3_FPCTZ_CMD_FINGER_DETECT_INIT (0x0C / FPC_WAKE_SETUP) after
 *     probe, selftest, reset, detach, enroll end, identify, cancel, or proxy calls
 *     so op3touch.sys GPIO 95 Home button remains 100% live and responsive.
 *   - Zero access to SPMI (0x0400A000/0x04400000/0x04C00000), USB QSCRATCH,
 *     Display GPIO 26, or any I2C/Touch/Key/Amp/Battery QUP MMIO.
 */

#include <stdint.h>
#include "op3fpcwbdi_abi.h"

typedef int32_t  NTSTATUS;
typedef uint8_t  BOOLEAN;
typedef uint8_t  UCHAR;
typedef uint8_t  KIRQL;
typedef uint16_t USHORT;
typedef uint16_t WCHAR;
typedef uint32_t ULONG;
typedef int32_t  LONG;
typedef uint32_t KSPIN_LOCK;
typedef uint64_t ULONGLONG;
typedef int64_t  LONGLONG;
typedef void    *PVOID;
typedef void    *HANDLE;

#define STATUS_SUCCESS                  ((NTSTATUS)0x00000000L)
#define STATUS_TIMEOUT                  ((NTSTATUS)0x00000102L)
#define STATUS_PENDING                  ((NTSTATUS)0x00000103L)
#define STATUS_UNSUCCESSFUL             ((NTSTATUS)0xC0000001L)
#define STATUS_INVALID_PARAMETER        ((NTSTATUS)0xC000000DL)
#define STATUS_NO_SUCH_DEVICE           ((NTSTATUS)0xC000000EL)
#define STATUS_INVALID_DEVICE_REQUEST   ((NTSTATUS)0xC0000010L)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xC0000016L)
#define STATUS_BUFFER_TOO_SMALL         ((NTSTATUS)0xC0000023L)
#define STATUS_INSUFFICIENT_RESOURCES   ((NTSTATUS)0xC000009AL)
#define STATUS_DEVICE_NOT_CONNECTED     ((NTSTATUS)0xC000009DL)
#define STATUS_DEVICE_NOT_READY         ((NTSTATUS)0xC00000A3L)
#define STATUS_NOT_SUPPORTED            ((NTSTATUS)0xC00000BBL)
#define STATUS_CANCELLED                ((NTSTATUS)0xC0000120L)
#define NT_SUCCESS(s)                   ((NTSTATUS)(s) >= 0)

#define IRP_MJ_CREATE                   0x00U
#define IRP_MJ_CLOSE                    0x02U
#define IRP_MJ_DEVICE_CONTROL           0x0EU
#define IRP_MJ_CLEANUP                  0x12U
#define IRP_MJ_POWER                    0x16U
#define IRP_MJ_SYSTEM_CONTROL           0x17U
#define IRP_MJ_PNP                      0x1BU

#define IRP_MN_START_DEVICE             0x00U
#define IRP_MN_QUERY_REMOVE_DEVICE      0x01U
#define IRP_MN_REMOVE_DEVICE            0x02U
#define IRP_MN_CANCEL_REMOVE_DEVICE     0x03U
#define IRP_MN_STOP_DEVICE              0x04U
#define IRP_MN_QUERY_STOP_DEVICE        0x05U
#define IRP_MN_CANCEL_STOP_DEVICE       0x06U
#define IRP_MN_SURPRISE_REMOVAL         0x17U

#define SL_PENDING_RETURNED             0x01U

#define FILE_DEVICE_BIOMETRIC           0x00000044U
#define FILE_DEVICE_SECURE_OPEN         0x00000100U
#define DO_BUFFERED_IO                  0x00000004U
#define DO_DEVICE_INITIALIZING          0x00000080U
#define PAGE_READONLY_NOCACHE           0x00000202U
#define PAGE_READWRITE_NOCACHE          0x00000204U
#define FILE_READ_DATA_WRITE_DATA       0x0012019FU

#define OP3F_POOL_TAG                   0x4633504FU /* 'OP3F' */
#define OP3F_MM_NONCACHED               0U          /* MEMORY_CACHING_TYPE::MmNonCached */

/* ---- Binary-verified ARM32 WDM structures (matching retail ntoskrnl.exe & op3touch.c) ---- */
typedef union _PHYSICAL_ADDRESS {
    struct {
        ULONG LowPart;
        LONG  HighPart;
    };
    LONGLONG QuadPart;
} PHYSICAL_ADDRESS;
_Static_assert(sizeof(PHYSICAL_ADDRESS) == 8U && _Alignof(PHYSICAL_ADDRESS) == 8U, "PHYSICAL_ADDRESS must be 8B/8-aligned");

typedef struct {
    USHORT Length;
    USHORT MaximumLength;
    WCHAR *Buffer;
} UNICODE_STRING;

typedef struct {
    ULONG  Length;
    HANDLE RootDirectory;
    UNICODE_STRING *ObjectName;
    ULONG  Attributes;
    PVOID  SecurityDescriptor;
    PVOID  SecurityQualityOfService;
} OBJECT_ATTRIBUTES;

typedef struct {
    NTSTATUS Status;
    ULONG    Information;
} IO_STATUS_BLOCK;

typedef struct {
    ULONG raw[4]; /* 16 B, 4-byte aligned for ARMv7 STRD/LDREX in KeInitializeEvent */
} KEVENT;
_Static_assert(sizeof(KEVENT) == 16U && _Alignof(KEVENT) == 4U, "KEVENT must be 16B and 4B-aligned");

typedef struct {
    ULONG  Data1;
    USHORT Data2;
    USHORT Data3;
    UCHAR  Data4[8];
} OP3F_GUID;
_Static_assert(sizeof(OP3F_GUID) == 16U, "GUID must be 16 bytes");

struct _DEVICE_OBJECT;
struct _DRIVER_OBJECT;
struct _IRP;

typedef NTSTATUS (*PDRIVER_DISPATCH)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef NTSTATUS (*PDRIVER_ADD_DEVICE)(struct _DRIVER_OBJECT *, struct _DEVICE_OBJECT *);
typedef void     (*PDRIVER_UNLOAD)(struct _DRIVER_OBJECT *);
typedef void     (*PDRIVER_CANCEL)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(struct _DEVICE_OBJECT *, struct _IRP *, PVOID);

typedef struct {
    struct _DRIVER_OBJECT *DriverObject;
    PDRIVER_ADD_DEVICE     AddDevice;
} DRIVER_EXTENSION;

typedef struct _DRIVER_OBJECT {
    uint8_t           pad0[0x18];
    DRIVER_EXTENSION *DriverExtension;      /* +0x18 */
    uint8_t           pad1[0x34 - 0x1C];
    PDRIVER_UNLOAD    DriverUnload;         /* +0x34 */
    PDRIVER_DISPATCH  MajorFunction[28];    /* +0x38..+0xA7 */
} DRIVER_OBJECT;

typedef struct _DEVICE_OBJECT {
    uint8_t pad0[0x1C];
    ULONG   Flags;                          /* +0x1C */
    uint8_t pad1[0x28 - 0x20];
    PVOID   DeviceExtension;                /* +0x28 */
} DEVICE_OBJECT;

/* ARM32 IO_STACK_LOCATION: sizeof == 0x28 (verified in battc!0x16492 & op3touch.c) */
typedef struct _IO_STACK_LOCATION {
    UCHAR  MajorFunction;                   /* +0x00 */
    UCHAR  MinorFunction;                   /* +0x01 */
    UCHAR  Flags;                           /* +0x02 */
    UCHAR  Control;                         /* +0x03 */
    ULONG  pad_align;                       /* +0x04 */
    union {
        struct {
            ULONG OutputBufferLength;       /* +0x08 */
            ULONG InputBufferLength;        /* +0x0C */
            ULONG IoControlCode;            /* +0x10 */
            PVOID Type3InputBuffer;         /* +0x14 */
        } DeviceIoControl;
        ULONG raw[4];                       /* +0x08..+0x17 */
    } Parameters;
    DEVICE_OBJECT         *DeviceObject;    /* +0x18 */
    PVOID                  FileObject;      /* +0x1C */
    PIO_COMPLETION_ROUTINE CompletionRoutine;/* +0x20 */
    PVOID                  Context;         /* +0x24 */
} IO_STACK_LOCATION;

/* ARM32 IRP: binary-verified offsets (op3touch.c L146-162 & battc!0x165a8) */
typedef struct _IRP {
    uint8_t            pad0[0x0C];
    PVOID              SystemBuffer;        /* +0x0C (AssociatedIrp.SystemBuffer) */
    uint8_t            pad1[0x18 - 0x10];
    IO_STATUS_BLOCK    IoStatus;            /* +0x18 */
    UCHAR              RequestorMode;       /* +0x20 */
    BOOLEAN            PendingReturned;     /* +0x21 */
    int8_t             StackCount;          /* +0x22 */
    int8_t             CurrentLocation;     /* +0x23 */
    BOOLEAN            Cancel;              /* +0x24 */
    KIRQL              CancelIrql;          /* +0x25 */
    UCHAR              ApcEnvironment;      /* +0x26 */
    UCHAR              AllocationFlags;     /* +0x27 */
    uint8_t            pad2[0x38 - 0x28];
    PDRIVER_CANCEL     CancelRoutine;       /* +0x38 */
    PVOID              UserBuffer;          /* +0x3C */
    uint8_t            pad3[0x60 - 0x40];
    IO_STACK_LOCATION *CurrentStackLocation;/* +0x60 */
} IRP;

_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28U, "IO_STACK_LOCATION must be 0x28 on ARM32");
_Static_assert(__builtin_offsetof(IO_STACK_LOCATION, Parameters.DeviceIoControl.OutputBufferLength) == 0x08U, "OutputBufferLength +0x08");
_Static_assert(__builtin_offsetof(IO_STACK_LOCATION, Parameters.DeviceIoControl.IoControlCode) == 0x10U, "IoControlCode +0x10");
_Static_assert(__builtin_offsetof(IRP, SystemBuffer) == 0x0CU, "IRP.SystemBuffer must be +0x0C");
_Static_assert(__builtin_offsetof(IRP, IoStatus) == 0x18U, "IRP.IoStatus must be +0x18");
_Static_assert(__builtin_offsetof(IRP, Cancel) == 0x24U, "IRP.Cancel must be +0x24");
_Static_assert(__builtin_offsetof(IRP, CancelIrql) == 0x25U, "IRP.CancelIrql must be +0x25");
_Static_assert(__builtin_offsetof(IRP, CancelRoutine) == 0x38U, "IRP.CancelRoutine must be +0x38");
_Static_assert(__builtin_offsetof(IRP, CurrentStackLocation) == 0x60U, "IRP.CurrentStackLocation must be +0x60");

/* {E2B5183A-99EA-4CC3-AD6B-80CA8D715B80} — GUID_DEVINTERFACE_BIOMETRIC_READER */
static const OP3F_GUID k_guid_wbdi_reader = {
    0xE2B5183AU, 0x99EAU, 0x4CC3U,
    { 0xADU, 0x6BU, 0x80U, 0xCAU, 0x8DU, 0x71U, 0x5BU, 0x80U }
};

/* {2A51AA84-2DFF-468C-9629-B50103B969D9} — QcTrEE fpctzapp.mbn SecureService */
static const OP3F_GUID k_guid_fpctzapp = {
    0x2A51AA84U, 0x2DFFU, 0x468CU,
    { 0x96U, 0x29U, 0xB5U, 0x01U, 0x03U, 0xB9U, 0x69U, 0xD9U }
};

/* {6FE69556-704A-47A0-8F24-C28D936FDA47} — GUID_CONSOLE_DISPLAY_STATE (0=Off, 1=On, 2=Dimmed) */
static const OP3F_GUID k_guid_console_display_state = {
    0x6FE69556U, 0x704AU, 0x47A0U,
    { 0x8FU, 0x24U, 0xC2U, 0x8DU, 0x93U, 0x6FU, 0xDAU, 0x47U }
};

typedef NTSTATUS (*PPOWER_SETTING_CALLBACK)(const OP3F_GUID *, PVOID, ULONG, PVOID);

/* ---- Retail ntoskrnl.exe & HAL.dll imports (100% verified against retail ntoskrnl.exe ABI!) ---- */
__declspec(dllimport) NTSTATUS IoCreateDevice(DRIVER_OBJECT *, ULONG, UNICODE_STRING *, ULONG, ULONG, BOOLEAN, DEVICE_OBJECT **);
__declspec(dllimport) DEVICE_OBJECT *IoAttachDeviceToDeviceStack(DEVICE_OBJECT *, DEVICE_OBJECT *);
__declspec(dllimport) void     IoDetachDevice(DEVICE_OBJECT *);
__declspec(dllimport) void     IoDeleteDevice(DEVICE_OBJECT *);
__declspec(dllimport) NTSTATUS IoRegisterDeviceInterface(DEVICE_OBJECT *, const OP3F_GUID *, UNICODE_STRING *, UNICODE_STRING *);
__declspec(dllimport) NTSTATUS IoSetDeviceInterfaceState(UNICODE_STRING *, BOOLEAN);
__declspec(dllimport) NTSTATUS IoGetDeviceInterfaces(const OP3F_GUID *, DEVICE_OBJECT *, ULONG, WCHAR **);
__declspec(dllimport) NTSTATUS IoGetDeviceObjectPointer(UNICODE_STRING *, ULONG, PVOID *, DEVICE_OBJECT **);
__declspec(dllimport) IRP     *IoBuildDeviceIoControlRequest(ULONG, DEVICE_OBJECT *, PVOID, ULONG, PVOID, ULONG, BOOLEAN, KEVENT *, IO_STATUS_BLOCK *);
__declspec(dllimport) NTSTATUS IofCallDriver(DEVICE_OBJECT *, IRP *);
__declspec(dllimport) void     IofCompleteRequest(IRP *, int8_t);
__declspec(dllimport) void     IoAcquireCancelSpinLock(KIRQL *);
__declspec(dllimport) void     IoReleaseCancelSpinLock(KIRQL);
__declspec(dllimport) PVOID    ExAllocatePoolWithTag(ULONG, ULONG, ULONG);
__declspec(dllimport) void     ExFreePoolWithTag(PVOID, ULONG);
__declspec(dllimport) void     ExFreePool(PVOID);
__declspec(dllimport) NTSTATUS ExCreateCallback(PVOID *, OBJECT_ATTRIBUTES *, BOOLEAN, BOOLEAN);
__declspec(dllimport) void     ExNotifyCallback(PVOID, PVOID, PVOID);
__declspec(dllimport) void     PoStartNextPowerIrp(IRP *);
__declspec(dllimport) NTSTATUS PoCallDriver(DEVICE_OBJECT *, IRP *);
__declspec(dllimport) NTSTATUS PoRegisterPowerSettingCallback(DEVICE_OBJECT *, const OP3F_GUID *, PPOWER_SETTING_CALLBACK, PVOID, PVOID *);
__declspec(dllimport) NTSTATUS PoUnregisterPowerSettingCallback(PVOID);
__declspec(dllimport) void     KeInitializeSpinLock(KSPIN_LOCK *);
__declspec(dllimport) KIRQL    KeAcquireSpinLockRaiseToDpc(KSPIN_LOCK *);
__declspec(dllimport) void     KeReleaseSpinLock(KSPIN_LOCK *, KIRQL);
__declspec(dllimport) void     KeInitializeEvent(KEVENT *, ULONG, BOOLEAN);
__declspec(dllimport) ULONG    KeSetEvent(KEVENT *, ULONG, BOOLEAN);
__declspec(dllimport) void     KeClearEvent(KEVENT *);
__declspec(dllimport) NTSTATUS KeWaitForSingleObject(PVOID, ULONG, UCHAR, BOOLEAN, LONGLONG *);
__declspec(dllimport) NTSTATUS KeWaitForMultipleObjects(ULONG, PVOID *, ULONG, ULONG, UCHAR, BOOLEAN, LONGLONG *, PVOID);
__declspec(dllimport) ULONG    KeSetSystemAffinityThreadEx(ULONG);
__declspec(dllimport) void     KeRevertToUserAffinityThreadEx(ULONG);
__declspec(dllimport) NTSTATUS PsCreateSystemThread(HANDLE *, ULONG, PVOID, HANDLE, PVOID, void (*)(PVOID), PVOID);
__declspec(dllimport) NTSTATUS PsTerminateSystemThread(NTSTATUS);
__declspec(dllimport) NTSTATUS ObReferenceObjectByHandle(HANDLE, ULONG, PVOID, UCHAR, PVOID *, PVOID);
__declspec(dllimport) void     ObfDereferenceObject(PVOID);
__declspec(dllimport) NTSTATUS ZwClose(HANDLE);
__declspec(dllimport) PVOID    MmMapIoSpaceEx(ULONGLONG, ULONG, ULONG);
__declspec(dllimport) void     MmUnmapIoSpace(PVOID, ULONG);
__declspec(dllimport) PVOID    MmAllocateContiguousMemorySpecifyCache(ULONG, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, ULONG);
__declspec(dllimport) void     MmFreeContiguousMemorySpecifyCache(PVOID, ULONG, ULONG);
__declspec(dllimport) PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID);
__declspec(dllimport) void     KeStallExecutionProcessor(ULONG);
__declspec(dllimport) void     RtlInitUnicodeString(UNICODE_STRING *, const WCHAR *);
__declspec(dllimport) void     RtlFreeUnicodeString(UNICODE_STRING *);
__declspec(dllimport) NTSTATUS ZwCreateKey(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, ULONG, UNICODE_STRING *, ULONG, ULONG *);
__declspec(dllimport) NTSTATUS ZwSetValueKey(HANDLE, UNICODE_STRING *, ULONG, ULONG, PVOID, ULONG);
__declspec(dllimport) NTSTATUS ZwQueryValueKey(HANDLE, UNICODE_STRING *, ULONG, PVOID, ULONG, ULONG *);
__declspec(dllimport) NTSTATUS ZwFlushKey(HANDLE);

/* ---- OnePlus 3 FPC1020 Hardware Addresses (op3_dtb00.dts L15538 & bootshim32 L880) ---- */
#define OP3F_GCC_PHYS                   0x00300000ULL
#define OP3F_GCC_SIZE                   0x00054000U
#define OP3F_GCC_BLSP1_AHB_CBCR         0x17004U
#define OP3F_GCC_BLSP1_QUP1_SPI_CBCR    0x19004U
#define OP3F_GCC_BLSP1_QUP1_SPI_RCGR    0x1900CU
#define OP3F_GCC_BRANCH_ENA_VOTE        0x52004U /* bit 17 = BLSP1 AHB */

#define OP3F_TLMM_GPIO14_PHYS           0x0101E000ULL /* fpc,gpio_1V8_EN */
#define OP3F_TLMM_GPIO25_PHYS           0x01029000ULL /* fpc,id0 (RO strap) */
#define OP3F_TLMM_GPIO86_PHYS           0x01066000ULL /* fpc,reset-gpio */
#define OP3F_TLMM_GPIO95_PHYS           0x0106F000ULL /* fpc,irq-gpio */
#define OP3F_TLMM_GPIO143_PHYS          0x0109F000ULL /* fpc,id1 (RO strap) */
#define OP3F_TLMM_PAGE_SIZE             0x00001000U

#define OP3F_PROBE_DEFER_MS             3000LL /* let op3touch.sys complete initial boot setup */
#define OP3F_TREE_RETRY_MS              1000LL
#define OP3F_TREE_MAX_RETRIES           30U
#define OP3F_CAPTURE_POLL_MS            25LL   /* passive cmd 0x0B/0x0A poll interval */
#define OP3F_CAPTURE_SETTLE_MS          35LL   /* fingertip settle delay between 0x0A->5 and 0x1B */
#define OP3F_CAPTURE_RETRY_MS           40LL   /* short retry delay before retrying cmd 0x1B */
#define OP3F_CAPTURE_MAX_RETRIES        3U
#define OP3F_CAPTURE_ERR_LIMIT          5U

static inline ULONG mmio_rd(const volatile ULONG *base, ULONG off) {
    return base[off >> 2];
}

static inline void mmio_wr(volatile ULONG *base, ULONG off, ULONG val) {
    base[off >> 2] = val;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void io_skip_stack(IRP *irp) {
    irp->CurrentLocation++;
    irp->CurrentStackLocation++;
}

static inline void io_copy_stack_to_next(IRP *irp) {
    const ULONG *src = (const ULONG *)irp->CurrentStackLocation;
    IO_STACK_LOCATION *next = irp->CurrentStackLocation - 1;
    ULONG *dst = (ULONG *)next;
    for (int i = 0; i < 8; ++i) dst[i] = src[i];
    next->Control = 0U;
}

static inline void io_set_completion(IRP *irp, PIO_COMPLETION_ROUTINE fn, PVOID ctx) {
    IO_STACK_LOCATION *next = irp->CurrentStackLocation - 1;
    next->CompletionRoutine = fn;
    next->Context = ctx;
    next->Control = 0xE0U;
}

/* ---- Diagnostic breadcrumbs: HKLM\SYSTEM\CurrentControlSet\Services\op3fpcwbdi\Parameters ---- */
static HANDLE reg_open_params(void) {
    UNICODE_STRING kpath;
    OBJECT_ATTRIBUTES oa;
    HANDLE hk = 0;
    RtlInitUnicodeString(&kpath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\op3fpcwbdi\\Parameters");
    op3f_mem_zero(&oa, (ULONG)sizeof(oa));
    oa.Length = (ULONG)sizeof(oa);
    oa.ObjectName = &kpath;
    oa.Attributes = 0x00000240U; /* OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE */
    if (!NT_SUCCESS(ZwCreateKey(&hk, 0x00020006U /* KEY_WRITE */, &oa, 0U, 0, 0U, 0))) {
        return 0;
    }
    return hk;
}

static void reg_set_dword(HANDLE hk, const WCHAR *name, ULONG val) {
    if (!hk) return;
    UNICODE_STRING vname;
    RtlInitUnicodeString(&vname, name);
    ZwSetValueKey(hk, &vname, 0U, 4U /* REG_DWORD */, &val, (ULONG)sizeof(val));
}

static void reg_log_single_dword(const WCHAR *name, ULONG val) {
    HANDLE hk = reg_open_params();
    if (!hk) return;
    reg_set_dword(hk, name, val);
    ZwFlushKey(hk);
    ZwClose(hk);
}

/* ---- Device Extension (NonPagedPool via IoCreateDevice) ---- */
typedef struct {
    DEVICE_OBJECT  *fdo;
    DEVICE_OBJECT  *pdo;
    DEVICE_OBJECT  *lower_dev;

    KSPIN_LOCK      state_lock;
    KEVENT          ta_mutex;            /* SynchronizationEvent (initially signaled) */
    KEVENT          stop_event;          /* NotificationEvent */
    KEVENT          display_on_event;    /* NotificationEvent: signaled while display_on != 0 */
    KEVENT          capture_wake_event;  /* SynchronizationEvent */
    KEVENT          capture_cancel_event;/* NotificationEvent */
    PVOID           disp_cb_handle;      /* PoRegisterPowerSettingCallback(GUID_CONSOLE_DISPLAY_STATE) */
    NTSTATUS        disp_cb_rc;
    volatile ULONG  display_on;          /* 1 = On/Dimmed, 0 = Off */
    ULONG           disp_sleep_count;
    ULONG           disp_wake_count;
    PVOID           probe_thread_obj;
    PVOID           capture_thread_obj;
    IRP            *pending_capture_irp; /* guarded exclusively by Cancel SpinLock */
    volatile ULONG  stop_flag;

    /* QcTrEE fpctzapp.mbn session */
    PVOID           tree_fo;
    DEVICE_OBJECT  *tree_dev;
    ULONG           ta_buf[OP3F_TA_BUF_WORDS * 2U]; /* 128 B contiguous NonPagedPool req+resp */

    /* WBDI interface registration */
    UNICODE_STRING  wbdi_sym;
    UCHAR           wbdi_registered;
    UCHAR           wbdi_enabled;
    UCHAR           hw_started;
    UCHAR           reserved0;

    /* Stage-2 HP 0x00442014 <-> OP3 TA translator state */
    OP3F_STAGE2_STATE s2;

    /* Coexistence callback \Callback\Op3FpcBioActive with op3touch.sys Home button */
    KEVENT          bio_cb_mutex;        /* SynchronizationEvent (PASSIVE_LEVEL serializer for bio_active + ExNotifyCallback) */
    PVOID           bio_cb_obj;
    volatile ULONG  bio_active;
    volatile ULONG  capture_awaiting_consume;
    volatile ULONG  ta_bio_busy;
    volatile ULONG  capture_cancelled_flag;
    UCHAR           need_finger_lift;
    UCHAR           reserved1[3];
    ULONG           bio_active_transitions;
    ULONG           last_cap_phase;
    ULONG           last_cap_ta_rc;

    /* Diagnostics */
    ULONG           gpio14_before;
    ULONG           gpio86_before;
    ULONG           gpio95_before;
    ULONG           last_ioctl_code;
    NTSTATUS        last_ioctl_rc;
    ULONG           hp_bridge_count;
    ULONG           hp_bridge_in_len;
    ULONG           hp_bridge_out_len;
    ULONG           hp_bridge_word0;
    ULONG           hp_bridge_word1;
    ULONG           capture_ok_count;
    ULONG           capture_fail_count;
    ULONG           capture_cancel_count;
    ULONG           log_updates;

    OP3F_PROBE_STATE probe;
} OP3F_DEV_EXT;

/* ---- Safe BLSP1 Clock & FPC1020 Power/Reset Check (zero disruption if bootshim powered) ---- */
static void op3f_ensure_blsp1_clocks(void) {
    volatile ULONG *gcc = (volatile ULONG *)MmMapIoSpaceEx(OP3F_GCC_PHYS, OP3F_GCC_SIZE, PAGE_READWRITE_NOCACHE);
    if (!gcc) return;

    ULONG vote = mmio_rd(gcc, OP3F_GCC_BRANCH_ENA_VOTE);
    if ((vote & (1U << 17)) == 0U) {
        mmio_wr(gcc, OP3F_GCC_BRANCH_ENA_VOTE, vote | (1U << 17));
        for (ULONG i = 0U; i < 2000U && (mmio_rd(gcc, OP3F_GCC_BLSP1_AHB_CBCR) & 0x80000000U); ++i) {
            KeStallExecutionProcessor(1U);
        }
    }
    ULONG cbcr = mmio_rd(gcc, OP3F_GCC_BLSP1_QUP1_SPI_CBCR);
    if ((cbcr & 1U) == 0U || (cbcr & 0x80000000U) != 0U) {
        if ((mmio_rd(gcc, OP3F_GCC_BLSP1_QUP1_SPI_RCGR) & 0x80000000U) != 0U) {
            mmio_wr(gcc, OP3F_GCC_BLSP1_QUP1_SPI_RCGR + 4U, 0U);
            mmio_wr(gcc, OP3F_GCC_BLSP1_QUP1_SPI_RCGR, mmio_rd(gcc, OP3F_GCC_BLSP1_QUP1_SPI_RCGR) | 1U);
            for (ULONG i = 0U; i < 2000U && (mmio_rd(gcc, OP3F_GCC_BLSP1_QUP1_SPI_RCGR) & 1U); ++i) {
                KeStallExecutionProcessor(1U);
            }
        }
        mmio_wr(gcc, OP3F_GCC_BLSP1_QUP1_SPI_CBCR, cbcr | 1U);
        for (ULONG i = 0U; i < 2000U && (mmio_rd(gcc, OP3F_GCC_BLSP1_QUP1_SPI_CBCR) & 0x80000000U); ++i) {
            KeStallExecutionProcessor(1U);
        }
    }
    MmUnmapIoSpace((PVOID)gcc, OP3F_GCC_SIZE);
}

static void op3f_check_and_prepare_gpios(OP3F_DEV_EXT *d) {
    volatile ULONG *g14  = (volatile ULONG *)MmMapIoSpaceEx(OP3F_TLMM_GPIO14_PHYS,  OP3F_TLMM_PAGE_SIZE, PAGE_READWRITE_NOCACHE);
    volatile ULONG *g86  = (volatile ULONG *)MmMapIoSpaceEx(OP3F_TLMM_GPIO86_PHYS,  OP3F_TLMM_PAGE_SIZE, PAGE_READWRITE_NOCACHE);
    volatile ULONG *g95  = (volatile ULONG *)MmMapIoSpaceEx(OP3F_TLMM_GPIO95_PHYS,  OP3F_TLMM_PAGE_SIZE, PAGE_READWRITE_NOCACHE);
    const volatile ULONG *g25  = (const volatile ULONG *)MmMapIoSpaceEx(OP3F_TLMM_GPIO25_PHYS,  OP3F_TLMM_PAGE_SIZE, PAGE_READONLY_NOCACHE);
    const volatile ULONG *g143 = (const volatile ULONG *)MmMapIoSpaceEx(OP3F_TLMM_GPIO143_PHYS, OP3F_TLMM_PAGE_SIZE, PAGE_READONLY_NOCACHE);

    ULONG io25  = g25  ? mmio_rd(g25,  4U) : 0U;
    ULONG io143 = g143 ? mmio_rd(g143, 4U) : 0U;
    d->probe.StrapIds = op3f_decode_straps(io25, io143);

    if (g14) d->gpio14_before = (mmio_rd(g14, 0U) & 0xFFFFU) | ((mmio_rd(g14, 4U) & 0xFFFFU) << 16);
    if (g86) d->gpio86_before = (mmio_rd(g86, 0U) & 0xFFFFU) | ((mmio_rd(g86, 4U) & 0xFFFFU) << 16);
    if (g95) d->gpio95_before = (mmio_rd(g95, 0U) & 0xFFFFU) | ((mmio_rd(g95, 4U) & 0xFFFFU) << 16);

    /* Only power/reset FPC1020 if GPIO14 (1V8_EN) is NOT already driven HIGH output.
     * When bootshim32 + op3touch.sys are active, GPIO14 is already HIGH so we leave
     * the live sensor completely undisturbed! */
    BOOLEAN already_powered = (g14 && ((mmio_rd(g14, 0U) & (1U << 9)) != 0U) && ((mmio_rd(g14, 4U) & 2U) != 0U)) ? 1U : 0U;
    if (!already_powered && g14 && g86 && g95) {
        d->probe.PoweredByDriver = 1U;
        mmio_wr(g14, 0U, (1U << 9) | (3U << 6)); /* output, 8mA */
        mmio_wr(g86, 0U, (1U << 9) | (3U << 6)); /* output, 8mA */
        mmio_wr(g95, 0U, 1U);                    /* input, pull-down */
        mmio_wr(g14, 4U, 0U);
        KeStallExecutionProcessor(3000U);
        mmio_wr(g14, 4U, 2U);                    /* 1V8_EN HIGH */
        KeStallExecutionProcessor(3000U);
        mmio_wr(g86, 4U, 2U);
        KeStallExecutionProcessor(3000U);
        mmio_wr(g86, 4U, 0U);                    /* RESET LOW */
        KeStallExecutionProcessor(3000U);
        mmio_wr(g86, 4U, 2U);                    /* RESET HIGH */
        KeStallExecutionProcessor(3000U);
    } else {
        d->probe.PoweredByDriver = 0U;
    }

    if (g143) MmUnmapIoSpace((PVOID)g143, OP3F_TLMM_PAGE_SIZE);
    if (g25)  MmUnmapIoSpace((PVOID)g25,  OP3F_TLMM_PAGE_SIZE);
    if (g95)  MmUnmapIoSpace((PVOID)g95,  OP3F_TLMM_PAGE_SIZE);
    if (g86)  MmUnmapIoSpace((PVOID)g86,  OP3F_TLMM_PAGE_SIZE);
    if (g14)  MmUnmapIoSpace((PVOID)g14,  OP3F_TLMM_PAGE_SIZE);
}

/* ---- Serialized CPU0-Pinned QcTrEE fpctzapp.mbn Transport (proven in op3touch.c) ---- */
static NTSTATUS op3f_tree_send_once(
    OP3F_DEV_EXT *d,
    OP3F_TR_EXECUTE_IN *in,
    OP3F_TR_EXECUTE_OUT *out,
    BOOLEAN internal)
{
    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    KeInitializeEvent(&ev, 0U /* NotificationEvent */, 0U);
    iosb.Status = STATUS_SUCCESS;
    iosb.Information = 0U;

    IRP *irp = IoBuildDeviceIoControlRequest(
        OP3F_IOCTL_TR_EXECUTE_FUNCTION,
        d->tree_dev,
        in,
        (ULONG)sizeof(*in),
        out,
        (ULONG)sizeof(*out),
        internal,
        &ev,
        &iosb);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;

    (irp->CurrentStackLocation - 1)->FileObject = d->tree_fo;
    NTSTATUS st = IofCallDriver(d->tree_dev, irp);
    if (st == STATUS_PENDING) {
        (void)KeWaitForSingleObject(&ev, 0U, 0U, 0U, 0);
        st = iosb.Status;
    }
    return st;
}

static NTSTATUS op3f_tree_open_locked(OP3F_DEV_EXT *d) {
    if (d->tree_dev && d->tree_fo) return STATUS_SUCCESS;

    WCHAR *links = 0;
    NTSTATUS st = IoGetDeviceInterfaces(&k_guid_fpctzapp, 0, 0U /* active only */, &links);
    if (!NT_SUCCESS(st) || !links || links[0] == 0U) {
        if (links) ExFreePool(links);
        return NT_SUCCESS(st) ? STATUS_NO_SUCH_DEVICE : st;
    }

    UNICODE_STRING us;
    RtlInitUnicodeString(&us, links);
    PVOID fo = 0;
    DEVICE_OBJECT *dev = 0;
    st = IoGetDeviceObjectPointer(&us, FILE_READ_DATA_WRITE_DATA, &fo, &dev);
    ExFreePool(links);
    if (!NT_SUCCESS(st) || !fo || !dev) {
        if (fo) ObfDereferenceObject(fo);
        return NT_SUCCESS(st) ? STATUS_NO_SUCH_DEVICE : st;
    }

    d->tree_fo  = fo;
    d->tree_dev = dev;
    return STATUS_SUCCESS;
}

/* Executes one 64B req / 64B resp command on fpctzapp.mbn pinned to CPU0 under ta_mutex. */
static NTSTATUS op3f_ta_exec_locked(
    OP3F_DEV_EXT *d,
    const ULONG req_in[OP3F_TA_BUF_WORDS],
    ULONG req_out[OP3F_TA_BUF_WORDS],
    ULONG resp_out[OP3F_TA_BUF_WORDS])
{
    if (!d->tree_dev || !d->tree_fo) return STATUS_DEVICE_NOT_CONNECTED;
    op3f_ensure_blsp1_clocks();

    ULONG *buf = d->ta_buf;
    op3f_mem_zero(buf, (ULONG)sizeof(d->ta_buf));
    for (ULONG i = 0U; i < OP3F_TA_BUF_WORDS; ++i) {
        buf[i] = req_in[i];
    }
    buf[OP3F_TA_BUF_WORDS + 1U] = OP3F_TA_RESP_SENTINEL;
    buf[OP3F_TA_BUF_WORDS + 2U] = OP3F_TA_RESP_SENTINEL;

    OP3F_TR_EXECUTE_IN in;
    OP3F_TR_EXECUTE_OUT out;
    op3f_mem_zero(&in, (ULONG)sizeof(in));
    op3f_mem_zero(&out, (ULONG)sizeof(out));
    in.FunctionCode    = 0U; /* SecureAppServiceSend */
    in.InputBufferPtr  = (LONGLONG)(intptr_t)&buf[0];
    in.InputBufferLen  = (ULONGLONG)OP3F_TA_BUF_BYTES;
    in.OutputBufferPtr = (LONGLONG)(intptr_t)&buf[OP3F_TA_BUF_WORDS];
    in.OutputBufferLen = (ULONGLONG)OP3F_TA_BUF_BYTES;

    /* Pin SMC execution to CPU0 (proven necessary on MSM8996 QcTrEE) */
    ULONG old_aff = KeSetSystemAffinityThreadEx(1U);
    NTSTATUS st = op3f_tree_send_once(d, &in, &out, d->probe.TreeIoctlMode);
    if (st == STATUS_INVALID_DEVICE_REQUEST && !d->probe.TreeIoctlMode) {
        d->probe.TreeIoctlMode = 1U;
        op3f_mem_zero(&out, (ULONG)sizeof(out));
        st = op3f_tree_send_once(d, &in, &out, 1U);
    }
    KeRevertToUserAffinityThreadEx(old_aff);

    if (req_out) {
        for (ULONG i = 0U; i < OP3F_TA_BUF_WORDS; ++i) req_out[i] = buf[i];
    }
    if (resp_out) {
        for (ULONG i = 0U; i < OP3F_TA_BUF_WORDS; ++i) resp_out[i] = buf[OP3F_TA_BUF_WORDS + i];
    }
    return st;
}

static NTSTATUS op3f_ta_simple_cmd_locked(
    OP3F_DEV_EXT *d,
    ULONG cmd,
    ULONG arg1,
    ULONG *out_ta_rc,
    ULONG *out_req_val)
{
    ULONG req[OP3F_TA_BUF_WORDS];
    ULONG req_out[OP3F_TA_BUF_WORDS];
    ULONG resp[OP3F_TA_BUF_WORDS];
    op3f_mem_zero(req, (ULONG)sizeof(req));
    req[0] = cmd;
    req[1] = arg1;
    NTSTATUS st = op3f_ta_exec_locked(d, req, req_out, resp);
    if (out_ta_rc)   *out_ta_rc   = resp[1];
    if (out_req_val) *out_req_val = req_out[1];
    return st;
}

/* ---- Stage-2 Platform Callbacks for op3f_hp_bridge_dispatch ---- */
static OP3F_NTSTATUS op3f_cb_ta_exec(
    void *ctx,
    const OP3F_ULONG req_in[OP3F_TA_BUF_WORDS],
    OP3F_ULONG req_out[OP3F_TA_BUF_WORDS],
    OP3F_ULONG resp_out[OP3F_TA_BUF_WORDS])
{
    return op3f_ta_exec_locked((OP3F_DEV_EXT *)ctx, req_in, req_out, resp_out);
}

/*
 * Physically contiguous non-cached HLOS DMA buffer transport for QSEE shared-buffer
 * commands (0x26 VALIDATE_AUTH_CHALLENGE, 0x12 SET_TEMPLATE_DB, 0x14 GET_DB_BLOB).
 * Caller holds ta_mutex at PASSIVE_LEVEL.
 */
static OP3F_NTSTATUS op3f_cb_ta_shbuf_cmd(
    void *ctx,
    OP3F_ULONG cmd_id,
    OP3F_UCHAR *buf,
    OP3F_ULONG len,
    OP3F_BOOLEAN is_read_from_ta,
    OP3F_ULONG *out_ta_rc)
{
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)ctx;
    if (out_ta_rc) *out_ta_rc = 0xFFU;
    if (!d->tree_dev || !d->tree_fo) return STATUS_DEVICE_NOT_CONNECTED;
    if (!buf || len == 0U || len > OP3F_MAX_DB_BYTES) return STATUS_INVALID_PARAMETER;

    ULONG alloc_sz = (len + 0xFFFU) & ~0xFFFU;
    PHYSICAL_ADDRESS lo, hi, bnd;
    lo.QuadPart  = 0LL;
    hi.QuadPart  = 0xFFFFFFFFLL; /* 32-bit physical address required by OP3 fpctzapp req[1] */
    bnd.QuadPart = 0LL;

    PVOID va = MmAllocateContiguousMemorySpecifyCache(alloc_sz, lo, hi, bnd, OP3F_MM_NONCACHED);
    if (!va) return STATUS_INSUFFICIENT_RESOURCES;

    PHYSICAL_ADDRESS pa = MmGetPhysicalAddress(va);
    if (pa.QuadPart == 0LL || pa.HighPart != 0) {
        MmFreeContiguousMemorySpecifyCache(va, alloc_sz, OP3F_MM_NONCACHED);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    op3f_mem_zero(va, alloc_sz);
    if (!is_read_from_ta) {
        op3f_mem_copy(va, buf, len);
    }
    __asm__ volatile("dsb sy" ::: "memory");

    ULONG req[OP3F_TA_BUF_WORDS];
    ULONG resp[OP3F_TA_BUF_WORDS];
    op3f_mem_zero(req, (ULONG)sizeof(req));
    req[0] = cmd_id;
    req[1] = pa.LowPart;
    req[2] = len;

    NTSTATUS st = op3f_ta_exec_locked(d, req, 0, resp);
    __asm__ volatile("dsb sy" ::: "memory");

    if (out_ta_rc) *out_ta_rc = resp[1];
    if (NT_SUCCESS(st) && resp[1] == 0U && is_read_from_ta) {
        op3f_mem_copy(buf, va, len);
    }

    op3f_mem_zero(va, alloc_sz);
    MmFreeContiguousMemorySpecifyCache(va, alloc_sz, OP3F_MM_NONCACHED);
    return st;
}

static OP3F_UCHAR *op3f_cb_alloc_buf(void *ctx, OP3F_ULONG size) {
    (void)ctx;
    if (size == 0U || size > OP3F_MAX_DB_BYTES) return 0;
    return (OP3F_UCHAR *)ExAllocatePoolWithTag(0U /* NonPagedPool */, size, OP3F_POOL_TAG);
}

static void op3f_cb_free_buf(void *ctx, OP3F_UCHAR *ptr) {
    (void)ctx;
    if (ptr) ExFreePoolWithTag(ptr, OP3F_POOL_TAG);
}

static const OP3F_TA_OPS k_ta_ops = {
    op3f_cb_ta_exec,
    op3f_cb_ta_shbuf_cmd,
    op3f_cb_alloc_buf,
    op3f_cb_free_buf,
};

static void op3f_log_probe_state(OP3F_DEV_EXT *d) {
    if (d->log_updates >= 64U) return;
    d->log_updates++;
    HANDLE hk = reg_open_params();
    if (!hk) return;
    reg_set_dword(hk, L"Stage",               d->probe.Stage);
    reg_set_dword(hk, L"ProtocolStage",       (ULONG)d->probe.ProtocolStage);
    reg_set_dword(hk, L"ProbeDone",           (ULONG)d->probe.ProbeDone);
    reg_set_dword(hk, L"SensorReady",         (ULONG)d->probe.SensorReady);
    reg_set_dword(hk, L"PoweredByDriver",     (ULONG)d->probe.PoweredByDriver);
    reg_set_dword(hk, L"FpcStrapIds",         (ULONG)d->probe.StrapIds);
    reg_set_dword(hk, L"Gpio14Before",        d->gpio14_before);
    reg_set_dword(hk, L"Gpio86Before",        d->gpio86_before);
    reg_set_dword(hk, L"Gpio95Before",        d->gpio95_before);
    reg_set_dword(hk, L"TreeOpenRc",          (ULONG)d->probe.TreeOpenRc);
    reg_set_dword(hk, L"TreeIoctlMode",       (ULONG)d->probe.TreeIoctlMode);
    reg_set_dword(hk, L"TaInitRc",            d->probe.TaInitRc);
    reg_set_dword(hk, L"TaInfoRc",            d->probe.TaInfoRc);
    reg_set_dword(hk, L"SensorWidth",         (ULONG)d->probe.SensorWidth);
    reg_set_dword(hk, L"SensorHeight",        (ULONG)d->probe.SensorHeight);
    reg_set_dword(hk, L"TaModeRc",            d->probe.TaModeRc);
    reg_set_dword(hk, L"StorageType",         d->probe.StorageType);
    reg_set_dword(hk, L"TaCountRc",           d->probe.TaCountRc);
    reg_set_dword(hk, L"TemplateCount",       d->probe.TemplateCount);
    reg_set_dword(hk, L"SelfTestRc",          d->probe.SelfTestRc);
    reg_set_dword(hk, L"SelfTestResult",      d->probe.SelfTestResult);
    reg_set_dword(hk, L"WakeRearmRc",         d->probe.WakeRearmRc);
    reg_set_dword(hk, L"WbdiIfRc",            (ULONG)d->probe.WbdiIfRc);
    reg_set_dword(hk, L"IoctlGetAttrCount",   d->probe.IoctlGetAttrCount);
    reg_set_dword(hk, L"IoctlGetStatusCount", d->probe.IoctlGetStatusCount);
    reg_set_dword(hk, L"IoctlResetCount",     d->probe.IoctlResetCount);
    reg_set_dword(hk, L"IoctlOtherCount",     d->probe.IoctlOtherCount);
    reg_set_dword(hk, L"LastIoctlCode",       d->last_ioctl_code);
    reg_set_dword(hk, L"LastIoctlRc",         (ULONG)d->last_ioctl_rc);
    reg_set_dword(hk, L"HpBridgeCount",       d->hp_bridge_count);
    reg_set_dword(hk, L"HpBridgeInLen",       d->hp_bridge_in_len);
    reg_set_dword(hk, L"HpBridgeOutLen",      d->hp_bridge_out_len);
    reg_set_dword(hk, L"HpBridgeWord0",       d->hp_bridge_word0);
    reg_set_dword(hk, L"HpBridgeWord1",       d->hp_bridge_word1);
    reg_set_dword(hk, L"HpBridgeLastTargetCmd", d->s2.BridgeLastTargetCmd);
    reg_set_dword(hk, L"HpBridgeLastStatus",  (ULONG)d->s2.BridgeLastStatus);
    reg_set_dword(hk, L"HpEnrolBegin",        d->s2.EnrolBeginCount);
    reg_set_dword(hk, L"HpEnrolStep",         d->s2.EnrolStepCount);
    reg_set_dword(hk, L"HpEnrolComplete",     d->s2.EnrolCompleteCount);
    reg_set_dword(hk, L"HpEnrolUiStep",       (ULONG)d->s2.EnrollUiStep);
    reg_set_dword(hk, L"HpEnrolSubTouches",   d->s2.EnrolSubTouches);
    reg_set_dword(hk, L"HpEnrolLastProgress", (ULONG)d->s2.EnrolLastProgress);
    reg_set_dword(hk, L"HpEnrolBadAbsorbed",  d->s2.EnrolBadAbsorbed);
    reg_set_dword(hk, L"HpIdentifyCount",     d->s2.IdentifyCount);
    reg_set_dword(hk, L"HpIdentifyMatches",   d->s2.IdentifyMatchCount);
    reg_set_dword(hk, L"HpAuthOk",            d->s2.AuthHandshakeOk);
    reg_set_dword(hk, L"HpAuthFail",          d->s2.AuthHandshakeFail);
    reg_set_dword(hk, L"HpDbSaveCount",       d->s2.DbSaveCount);
    reg_set_dword(hk, L"HpDbLoadCount",       d->s2.DbLoadCount);
    reg_set_dword(hk, L"HpCaptureOk",         d->capture_ok_count);
    reg_set_dword(hk, L"HpCaptureFail",       d->capture_fail_count);
    reg_set_dword(hk, L"HpCaptureCancel",     d->capture_cancel_count);
    reg_set_dword(hk, L"LastCapPhase",        d->last_cap_phase);
    reg_set_dword(hk, L"LastCapTaRc",         d->last_cap_ta_rc);
    reg_set_dword(hk, L"LastTaCmd",           d->s2.LastTaCmd);
    reg_set_dword(hk, L"LastTaRc",            d->s2.LastTaRc);
    reg_set_dword(hk, L"BioActiveTransitions", d->bio_active_transitions);
    reg_set_dword(hk, L"BioActiveNow",        d->bio_active);
    reg_set_dword(hk, L"DispCbRc",            (ULONG)d->disp_cb_rc);
    reg_set_dword(hk, L"DisplayOn",           d->display_on);
    reg_set_dword(hk, L"DispSleepCount",      d->disp_sleep_count);
    reg_set_dword(hk, L"DispWakeCount",       d->disp_wake_count);
    ZwFlushKey(hk);
    ZwClose(hk);
}

/* ---- Coexistence IPC (\Callback\Op3FpcBioActive) with op3touch.sys Home button ----
 * Serialized at PASSIVE_LEVEL by bio_cb_mutex so ExNotifyCallback delivery order can
 * NEVER invert relative to d->bio_active and idle checks have zero TOCTOU window! */
static BOOLEAN op3f_has_pending_capture(OP3F_DEV_EXT *d) {
    _Alignas(4) KIRQL ci = 0U;
    IoAcquireCancelSpinLock(&ci);
    BOOLEAN has = (d->pending_capture_irp != 0) ? 1U : 0U;
    IoReleaseCancelSpinLock(ci);
    return has;
}

static void op3f_bio_set_active(OP3F_DEV_EXT *d, ULONG active) {
    ULONG want = active ? 1U : 0U;
    (void)KeWaitForSingleObject(&d->bio_cb_mutex, 0U, 0U, 0U, 0);
    ULONG prev = d->bio_active;
    d->bio_active = want;
    if (prev != want) {
        d->bio_active_transitions++;
        if (d->bio_cb_obj) {
            ExNotifyCallback(d->bio_cb_obj, (PVOID)(uintptr_t)want, 0);
        }
    }
    KeSetEvent(&d->bio_cb_mutex, 0U, 0U);
}

/* Release Home-button suppression ONLY when no enrollment, capture IRP, TA op, or pending consume is active. */
static void op3f_bio_release_if_idle(OP3F_DEV_EXT *d) {
    (void)KeWaitForSingleObject(&d->bio_cb_mutex, 0U, 0U, 0U, 0);
    BOOLEAN busy = op3f_has_pending_capture(d) ||
                   (d->s2.EnrollActive != 0U) ||
                   (d->capture_awaiting_consume != 0U) ||
                   (d->ta_bio_busy != 0U);
    if (!busy && d->bio_active != 0U) {
        d->bio_active = 0U;
        d->bio_active_transitions++;
        if (d->bio_cb_obj) {
            ExNotifyCallback(d->bio_cb_obj, (PVOID)0U, 0);
        }
    }
    KeSetEvent(&d->bio_cb_mutex, 0U, 0U);
}

static void op3f_bio_ta_enter(OP3F_DEV_EXT *d) {
    (void)KeWaitForSingleObject(&d->bio_cb_mutex, 0U, 0U, 0U, 0);
    d->ta_bio_busy++;
    if (d->bio_active == 0U) {
        d->bio_active = 1U;
        d->bio_active_transitions++;
        if (d->bio_cb_obj) {
            ExNotifyCallback(d->bio_cb_obj, (PVOID)1U, 0);
        }
    }
    KeSetEvent(&d->bio_cb_mutex, 0U, 0U);
}

static void op3f_bio_ta_leave(OP3F_DEV_EXT *d) {
    (void)KeWaitForSingleObject(&d->bio_cb_mutex, 0U, 0U, 0U, 0);
    if (d->ta_bio_busy > 0U) d->ta_bio_busy--;
    BOOLEAN busy = op3f_has_pending_capture(d) ||
                   (d->s2.EnrollActive != 0U) ||
                   (d->capture_awaiting_consume != 0U) ||
                   (d->ta_bio_busy != 0U);
    if (!busy && d->bio_active != 0U) {
        d->bio_active = 0U;
        d->bio_active_transitions++;
        if (d->bio_cb_obj) {
            ExNotifyCallback(d->bio_cb_obj, (PVOID)0U, 0);
        }
    }
    KeSetEvent(&d->bio_cb_mutex, 0U, 0U);
}

/* Discard any dangling TA enrollment session (caller MUST hold ta_mutex). */
static void op3f_abort_dangling_enrol_locked(OP3F_DEV_EXT *d) {
    if (d->s2.EnrollActive) {
        if (d->tree_dev && d->tree_fo) {
            ULONG erc = 0U;
            (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_END_ENROL, 0U, &erc, 0);
        }
        d->s2.EnrollActive = 0U;
        d->s2.AuthValidated = 0U;
    }
    op3f_s2_reset_enrol_cache(&d->s2);
}

/* ---- Phase 1 Display-Off Gating (GUID_CONSOLE_DISPLAY_STATE) ---- */
static NTSTATUS op3f_disp_power_cb(const OP3F_GUID *guid, PVOID val, ULONG len, PVOID ctx) {
    (void)guid;
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)ctx;
    if (!d || !val || len < (ULONG)sizeof(ULONG)) return STATUS_SUCCESS;
    ULONG st = *(const ULONG *)val;
    ULONG on = (st != 0U) ? 1U : 0U; /* 1=On, 2=Dimmed -> active; 0=Off -> pause capture polling at 0 Hz */
    ULONG prev = d->display_on;
    d->display_on = on;
    __asm__ volatile("dsb sy" ::: "memory");
    if (on) {
        KeSetEvent(&d->display_on_event, 0U, 0U);
    } else {
        KeClearEvent(&d->display_on_event);
    }
    if (prev != on) {
        if (on) d->disp_wake_count++;
        else    d->disp_sleep_count++;
    }
    return STATUS_SUCCESS;
}

/* Pause capture polling at 0 Hz while display_on == 0U; wakes immediately (0 ms latency)
 * when screen turns ON, pending capture IRP is cancelled, or driver stops.
 * Returns 1U to resume polling, 0U if capture was cancelled or driver is stopping. */
static BOOLEAN op3f_wait_display_on(OP3F_DEV_EXT *d) {
    if (d->display_on != 0U) return 1U;

    PVOID wait_objs[3];
    wait_objs[0] = &d->display_on_event;
    wait_objs[1] = &d->capture_cancel_event;
    wait_objs[2] = &d->stop_event;

    while (!d->stop_flag && d->display_on == 0U && op3f_has_pending_capture(d)) {
        NTSTATUS wst = KeWaitForMultipleObjects(
            3U, wait_objs, 1U /* WaitAny */, 0U /* Executive */, 0U /* KernelMode */,
            0U /* Alertable */, 0 /* Infinite */, 0);
        if (d->stop_flag || !op3f_has_pending_capture(d)) {
            return 0U;
        }
        if (wst == 1 /* STATUS_WAIT_1: stale capture_cancel_event from prior IRP */) {
            KeClearEvent(&d->capture_cancel_event);
        }
    }
    return (!d->stop_flag && op3f_has_pending_capture(d)) ? 1U : 0U;
}

/* ---- Cancellable Async IOCTL_BIOMETRIC_CAPTURE_DATA (0x00440014) Worker ---- */
static void op3f_cancel_capture_irp(DEVICE_OBJECT *dev, IRP *irp) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)dev->DeviceExtension;
    if (d->pending_capture_irp == irp) {
        d->pending_capture_irp = 0;
    }
    d->capture_cancelled_flag = 1U;
    d->capture_cancel_count++;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    KeSetEvent(&d->capture_cancel_event, 0U, 0U);
    KeSetEvent(&d->capture_wake_event, 0U, 0U);
    irp->IoStatus.Status      = STATUS_CANCELLED;
    irp->IoStatus.Information = 0U;
    IofCompleteRequest(irp, 0);
}

static void op3f_capture_sleep_ms(OP3F_DEV_EXT *d, LONGLONG ms) {
    LONGLONG delay = -(ms * 10000LL);
    (void)KeWaitForSingleObject(&d->capture_cancel_event, 0U, 0U, 0U, &delay);
}

/*
 * Binary-verified OP3 fpctzapp.mbn 3-phase capture flow:
 *   Phase 0 (cmd 0x0B fpc_ta_check_finger_lost -> 0x8684):
 *     Always resets fpc_lib_finger_present state [0x9b120+4] = 4!
 *     When need_finger_lift != 0 (after a prior tap), polls until rc == 6 (FINGER_LOST).
 *   Phase 1 (cmd 0x0A fpc_ta_check_finger_present -> 0x8514):
 *     State machine 4 -> 2 (rc=3) -> 0 (rc=1) -> finger detected (rc=5)!
 *     rc=4 (partial) / rc=6 (false wake) / rc=1 (waiting) keep polling.
 *   Phase 2 (cmd 0x1B fpc_ta_capture_image -> 0x5890 -> 0x8710):
 *     Captures 56x192 (0x2A00 B) image into TA buffer 0x96000, preprocesses & checks quality!
 *     rc=0 -> ACCEPT (ready for cmd 0x04 ENROL or cmd 0x08 IDENTIFY!)
 *     rc=6/9/10 -> retry once after settle delay, then REJECT (POOR_QUALITY) so enroll retries cleanly!
 */
static void op3f_capture_thread(PVOID ctx) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)ctx;

    while (!d->stop_flag) {
        /* If bio_active / EnrollActive / capture_awaiting_consume is still held with no pending
         * capture IRP, arm a watchdog so Home button & FPC_WAKE_SETUP ALWAYS recover cleanly!
         * During active EnrollActive, allow 60.0 s so the user can read "Now try another angle"
         * and tap "Next" without aborting the TA session! */
        BOOLEAN need_wdog = (!op3f_has_pending_capture(d) &&
                             (d->bio_active || d->s2.EnrollActive || d->capture_awaiting_consume)) ? 1U : 0U;
        LONGLONG wdog_timeout = d->s2.EnrollActive ? -600000000LL /* 60.0 s */ : -30000000LL /* 3.0 s */;
        NTSTATUS wst = KeWaitForSingleObject(
            &d->capture_wake_event, 0U, 0U, 0U, need_wdog ? &wdog_timeout : 0);
        if (d->stop_flag) break;

        if (!op3f_has_pending_capture(d)) {
            if (wst == STATUS_TIMEOUT && d->ta_bio_busy != 0U) {
                continue; /* bridge TA call currently in flight; keep watching */
            }
            if (wst != STATUS_TIMEOUT && d->capture_cancelled_flag == 0U) {
                continue; /* spurious/delayed capture_wake_event signal — do NOT abort enrollment! */
            }
            d->capture_cancelled_flag = 0U;
            if (!d->bio_active && !d->s2.EnrollActive && !d->capture_awaiting_consume) {
                continue; /* already cleanly released by Identify/EndEnroll! */
            }
            /* Cancelled capture OR abandoned-session watchdog: cleanly end any dangling
             * enrollment, re-arm FPC_WAKE_SETUP (0x0C), and release Home-button suppression! */
            (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
            op3f_abort_dangling_enrol_locked(d);
            if (d->tree_dev && d->tree_fo) {
                ULONG wrc = 0U;
                (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &wrc, 0);
            }
            KeSetEvent(&d->ta_mutex, 0U, 0U);
            d->capture_awaiting_consume = 0U;
            op3f_bio_release_if_idle(d);
            continue;
        }

        op3f_bio_set_active(d, 1U);

        OP3F_HRESULT cap_hr = OP3F_S_OK;
        ULONG cap_status = OP3F_WINBIO_SENSOR_ACCEPT;
        ULONG cap_reject = 0U;
        BOOLEAN cap_done = 0U;

        /* Outer milestone-pacing loop: during active enrollment, absorb extra OP3 56x192 sub-touches
         * (Phase 0 lift -> Phase 1 detect -> Phase 2 capture -> cmd 0x04 ENROL) inside the same
         * cancellable capture IRP until TA progress crosses the next HP UI milestone or 100%! */
        while (!d->stop_flag && !cap_done && op3f_has_pending_capture(d)) {
            ULONG err_streak = 0U;
            ULONG cap_retries = 0U;

            /* Phase 0: Reset finger_present state to 4 via cmd 0x0B; wait for finger lift if needed. */
            BOOLEAN reset_done = 0U;
            while (!d->stop_flag && !cap_done && (!reset_done || d->need_finger_lift)) {
                if (!op3f_has_pending_capture(d)) break;
                if (d->display_on == 0U) {
                    if (!op3f_wait_display_on(d)) break;
                    continue;
                }

                d->last_cap_phase = 1U; /* Phase 0: check_finger_lost / reset */
                (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                NTSTATUS tst = op3f_tree_open_locked(d);
                ULONG rc = 0xFFU;
                if (NT_SUCCESS(tst)) {
                    tst = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_CHECK_FINGER_LOST, 0U, &rc, 0);
                }
                KeSetEvent(&d->ta_mutex, 0U, 0U);
                d->last_cap_ta_rc = NT_SUCCESS(tst) ? rc : (ULONG)tst;

                if (!NT_SUCCESS(tst)) {
                    cap_hr     = OP3F_WINBIO_E_DEVICE_FAILURE;
                    cap_status = OP3F_WINBIO_SENSOR_FAILURE;
                    cap_done   = 1U;
                } else if (rc == 6U) {
                    /* Finger confirmed NOT on sensor, state reset to 4, sensor deep-slept! */
                    reset_done = 1U;
                    d->need_finger_lift = 0U;
                    err_streak = 0U;
                } else if (rc == 4U) {
                    /* Finger still touching sensor; state was already reset to 4. */
                    reset_done = 1U;
                    err_streak = 0U;
                    if (d->need_finger_lift) {
                        op3f_capture_sleep_ms(d, OP3F_CAPTURE_POLL_MS);
                    }
                } else {
                    err_streak++;
                    if (err_streak >= OP3F_CAPTURE_ERR_LIMIT) {
                        cap_hr     = OP3F_WINBIO_E_DEVICE_FAILURE;
                        cap_status = OP3F_WINBIO_SENSOR_FAILURE;
                        cap_done   = 1U;
                    } else {
                        op3f_capture_sleep_ms(d, OP3F_CAPTURE_POLL_MS);
                    }
                }
            }

            /* Phase 1 & Phase 2: Wait for finger down (cmd 0x0A -> rc=5), then capture (cmd 0x1B -> rc=0)! */
            err_streak = 0U;
            BOOLEAN need_next_subtouch = 0U;
            while (!d->stop_flag && !cap_done && !need_next_subtouch) {
                if (!op3f_has_pending_capture(d)) break;
                if (d->display_on == 0U) {
                    /* Best-effort deep-sleep & reset TA state via single cmd 0x0B before 0 Hz wait */
                    (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                    if (d->tree_dev && d->tree_fo) {
                        ULONG drc = 0U;
                        (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_CHECK_FINGER_LOST, 0U, &drc, 0);
                    }
                    KeSetEvent(&d->ta_mutex, 0U, 0U);
                    if (!op3f_wait_display_on(d)) break;
                    need_next_subtouch = 1U;
                    break;
                }

                d->last_cap_phase = 2U; /* Phase 1: check_finger_present (0x0A) */
                (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                NTSTATUS tst = op3f_tree_open_locked(d);
                ULONG rc = 0xFFU;
                if (NT_SUCCESS(tst)) {
                    tst = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_CHECK_FINGER_PRESENT, 0U, &rc, 0);
                }
                KeSetEvent(&d->ta_mutex, 0U, 0U);
                d->last_cap_ta_rc = NT_SUCCESS(tst) ? rc : (ULONG)tst;

                if (!NT_SUCCESS(tst)) {
                    cap_hr     = OP3F_WINBIO_E_DEVICE_FAILURE;
                    cap_status = OP3F_WINBIO_SENSOR_FAILURE;
                    cap_done   = 1U;
                    break;
                }

                if (rc == 3U) {
                    /* State 4 -> 2 setup done; advance immediately to state 2 -> 0 without sleeping! */
                    err_streak = 0U;
                    continue;
                }
                if (rc == 1U || rc == 4U || rc == 6U) {
                    /* 1=armed/waiting, 4=partial touch wait, 6=no subareas (auto-reset to 4) */
                    err_streak = 0U;
                    op3f_capture_sleep_ms(d, OP3F_CAPTURE_POLL_MS);
                    continue;
                }
                if (rc != 5U) {
                    /* rc == 10 (finger present error) or unexpected: retry up to limit */
                    err_streak++;
                    if (err_streak >= OP3F_CAPTURE_ERR_LIMIT) {
                        cap_hr     = OP3F_WINBIO_E_DEVICE_FAILURE;
                        cap_status = OP3F_WINBIO_SENSOR_FAILURE;
                        cap_done   = 1U;
                        break;
                    }
                    op3f_capture_sleep_ms(d, OP3F_CAPTURE_POLL_MS);
                    continue;
                }

                /* rc == 5: FINGER PRESENT! Let fingertip settle flat on 56x192 strip before cmd 0x1B. */
                op3f_capture_sleep_ms(d, OP3F_CAPTURE_SETTLE_MS);
                if (d->stop_flag || !op3f_has_pending_capture(d)) break;

                /* Phase 2: cmd 0x1B (fpc_ta_capture_image -> 0x8710) with lift-aware retries! */
                err_streak = 0U;
                cap_retries = 0U;
                BOOLEAN finger_lifted_early = 0U;
                while (!d->stop_flag && !cap_done && !need_next_subtouch && !finger_lifted_early) {
                    if (!op3f_has_pending_capture(d)) break;
                    if (d->display_on == 0U) {
                        (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                        if (d->tree_dev && d->tree_fo) {
                            ULONG drc = 0U;
                            (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_CHECK_FINGER_LOST, 0U, &drc, 0);
                        }
                        KeSetEvent(&d->ta_mutex, 0U, 0U);
                        if (!op3f_wait_display_on(d)) break;
                        need_next_subtouch = 1U;
                        break;
                    }

                    d->last_cap_phase = 3U; /* Phase 2: capture_image (0x1B) */
                    (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                    tst = op3f_tree_open_locked(d);
                    ULONG crc = 0xFFU;
                    if (NT_SUCCESS(tst)) {
                        tst = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_CAPTURE_IMAGE, 0U, &crc, 0);
                    }

                    if (!NT_SUCCESS(tst)) {
                        KeSetEvent(&d->ta_mutex, 0U, 0U);
                        d->last_cap_ta_rc = (ULONG)tst;
                        cap_hr     = OP3F_WINBIO_E_DEVICE_FAILURE;
                        cap_status = OP3F_WINBIO_SENSOR_FAILURE;
                        cap_done   = 1U;
                    } else if (crc == 0U) {
                        d->last_cap_ta_rc = 0U;
                        if (d->s2.EnrollActive != 0U) {
                            /* Run TA cmd 0x04 ENROL immediately under ta_mutex & pace to HP's 6-sample budget! */
                            OP3F_ULONG eprog = 0U, eres = 0U, erem = 1U;
                            OP3F_LONG  ehpst = -1;
                            op3f_s2_exec_ta_enrol_step(&d->s2, &k_ta_ops, d, &eprog, &eres, &ehpst, &erem);
                            OP3F_ULONG emit_rem = erem;
                            BOOLEAN do_emit = op3f_s2_should_emit_enrol_step(
                                &d->s2, ehpst, eprog, &emit_rem);
                            if (do_emit) {
                                d->s2.CachedEnrolValid = 1U;
                                d->s2.CachedEnrolHpSt  = ehpst;
                                d->s2.CachedEnrolRem   = emit_rem;
                            }
                            KeSetEvent(&d->ta_mutex, 0U, 0U);
                            d->need_finger_lift = 1U;
                            if (do_emit) {
                                cap_hr     = OP3F_S_OK;
                                cap_status = OP3F_WINBIO_SENSOR_ACCEPT;
                                cap_reject = 0U;
                                cap_done   = 1U;
                                d->capture_awaiting_consume = 1U;
                            } else {
                                /* Sub-touch accepted (below milestone) or bad sub-touch quietly absorbed:
                                 * loop back to Phase 0 (wait lift -> next tap) without completing IRP! */
                                need_next_subtouch = 1U;
                            }
                        } else {
                            KeSetEvent(&d->ta_mutex, 0U, 0U);
                            /* Non-enroll capture (Identify / duplicate check): ready for cmd 0x08 IDENTIFY! */
                            cap_hr     = OP3F_S_OK;
                            cap_status = OP3F_WINBIO_SENSOR_ACCEPT;
                            cap_reject = 0U;
                            cap_done   = 1U;
                            d->need_finger_lift = 1U;
                            d->capture_awaiting_consume = 1U;
                        }
                    } else {
                        KeSetEvent(&d->ta_mutex, 0U, 0U);
                        d->last_cap_ta_rc = crc;
                        if (cap_retries < OP3F_CAPTURE_MAX_RETRIES) {
                            cap_retries++;
                            op3f_capture_sleep_ms(d, OP3F_CAPTURE_RETRY_MS);
                            if (d->stop_flag || !op3f_has_pending_capture(d)) break;
                            /* Check if user lifted finger early before retrying cmd 0x1B */
                            (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                            ULONG lrc = 0xFFU;
                            NTSTATUS lst = op3f_tree_open_locked(d);
                            if (NT_SUCCESS(lst)) {
                                lst = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_CHECK_FINGER_LOST, 0U, &lrc, 0);
                            }
                            KeSetEvent(&d->ta_mutex, 0U, 0U);
                            if (NT_SUCCESS(lst) && lrc == 6U) {
                                /* Finger lifted early -> silently return to Phase 1 (cmd 0x0A)! */
                                d->need_finger_lift = 0U;
                                finger_lifted_early = 1U;
                            }
                        } else {
                            BOOLEAN emit_bad = 1U;
                            if (d->s2.EnrollActive != 0U) {
                                (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                                emit_bad = op3f_s2_on_enrol_capture_bad(&d->s2);
                                KeSetEvent(&d->ta_mutex, 0U, 0U);
                            }
                            if (emit_bad) {
                                /* Non-fatal poor quality / partial image -> Windows Hello asks to touch again */
                                cap_hr     = OP3F_WINBIO_E_BAD_CAPTURE;
                                cap_status = OP3F_WINBIO_SENSOR_REJECT;
                                cap_reject = OP3F_WINBIO_FP_POOR_QUALITY;
                                cap_done   = 1U;
                                d->need_finger_lift = 1U;
                            } else {
                                /* Quietly absorb 1st/2nd consecutive bad sub-touch during enrollment! */
                                d->need_finger_lift = 1U;
                                need_next_subtouch = 1U;
                            }
                        }
                    }
                }
            }
        }

        /* Take ownership of pending capture IRP atomically under Cancel SpinLock */
        IRP *irp = 0;
        _Alignas(4) KIRQL ci = 0U;
        IoAcquireCancelSpinLock(&ci);
        if (d->pending_capture_irp && !d->pending_capture_irp->Cancel) {
            irp = d->pending_capture_irp;
            irp->CancelRoutine = 0;
            d->pending_capture_irp = 0;
        }
        IoReleaseCancelSpinLock(ci);

        if (irp) {
            if (cap_done && !d->stop_flag && irp->SystemBuffer) {
                op3f_fill_capture_data(
                    (OP3F_WINBIO_CAPTURE_DATA *)irp->SystemBuffer,
                    cap_hr, cap_status, cap_reject);
                irp->IoStatus.Status      = STATUS_SUCCESS;
                irp->IoStatus.Information = (ULONG)sizeof(OP3F_WINBIO_CAPTURE_DATA);
                if (cap_status == OP3F_WINBIO_SENSOR_ACCEPT) {
                    d->capture_ok_count++;
                    if (d->capture_ok_count <= 3U) {
                        op3f_log_probe_state(d);
                    }
                } else {
                    d->capture_fail_count++;
                    op3f_log_probe_state(d);
                }
            } else {
                d->capture_awaiting_consume = 0U;
                irp->IoStatus.Status      = STATUS_CANCELLED;
                irp->IoStatus.Information = 0U;
            }
            IofCompleteRequest(irp, 0);
        } else {
            d->capture_awaiting_consume = 0U;
        }

        /* On cancel or stop, ALWAYS abort dangling enrollment (EngineAdapterDiscardEnrollment sends
         * zero IOCTLs!) and re-arm FPC_WAKE_SETUP (0x0C) so Home button is never stuck disabled!
         * On non-fatal BAD_CAPTURE during active Enroll, keep EnrollActive=1 so user can tap again. */
        BOOLEAN was_cancelled = (!cap_done || !irp || d->stop_flag) ? 1U : 0U;
        if (was_cancelled || cap_status != OP3F_WINBIO_SENSOR_ACCEPT) {
            if (was_cancelled || cap_status == OP3F_WINBIO_SENSOR_FAILURE || !d->s2.EnrollActive) {
                (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                if (was_cancelled || cap_status == OP3F_WINBIO_SENSOR_FAILURE) {
                    op3f_abort_dangling_enrol_locked(d);
                }
                if (d->tree_dev && d->tree_fo) {
                    ULONG wrc = 0U;
                    (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &wrc, 0);
                }
                KeSetEvent(&d->ta_mutex, 0U, 0U);
            }
            op3f_bio_release_if_idle(d);
        }
    }

    (void)PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---- Background Live Hardware Probe Thread ---- */
static void op3f_probe_thread(PVOID ctx) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)ctx;

    /* 1. Defer 3.0 s so op3touch.sys finishes its initial boot setup cleanly. */
    LONGLONG defer = -(OP3F_PROBE_DEFER_MS * 10000LL);
    if (KeWaitForSingleObject(&d->stop_event, 0U, 0U, 0U, &defer) == STATUS_SUCCESS || d->stop_flag) {
        (void)PsTerminateSystemThread(STATUS_SUCCESS);
        return;
    }

    op3f_ensure_blsp1_clocks();
    op3f_check_and_prepare_gpios(d);

    /* 2. Open QcTrEE fpctzapp.mbn SecureService (retry up to 30 s) */
    NTSTATUS open_st = STATUS_NO_SUCH_DEVICE;
    for (ULONG attempt = 0U; attempt < OP3F_TREE_MAX_RETRIES && !d->stop_flag; ++attempt) {
        (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
        open_st = op3f_tree_open_locked(d);
        KeSetEvent(&d->ta_mutex, 0U, 0U);
        if (NT_SUCCESS(open_st)) break;

        LONGLONG retry = -(OP3F_TREE_RETRY_MS * 10000LL);
        if (KeWaitForSingleObject(&d->stop_event, 0U, 0U, 0U, &retry) == STATUS_SUCCESS || d->stop_flag) {
            (void)PsTerminateSystemThread(STATUS_SUCCESS);
            return;
        }
    }

    d->probe.TreeOpenRc = open_st;
    if (NT_SUCCESS(open_st) && !d->stop_flag) {
        op3f_bio_ta_enter(d);
        (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);

        ULONG rc = 0xFFU, val = 0U;
        NTSTATUS st = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_INIT_SENSOR_CFG, 0U, &rc, &val);
        d->probe.TaInitRc = NT_SUCCESS(st) ? rc : (ULONG)st;

        /* cmd 0x1E: SET_ACTIVE_FINGERPRINT_SET(0) — required before DB/Enroll/Identify */
        if (d->probe.TaInitRc == 0U) {
            (void)op3f_s2_ensure_active_set(&d->s2, &k_ta_ops, d);
        }

        /* cmd 0x2E: GET_SENSOR_INFO -> width=56, height=192 */
        ULONG req[OP3F_TA_BUF_WORDS];
        ULONG resp[OP3F_TA_BUF_WORDS];
        op3f_mem_zero(req, (ULONG)sizeof(req));
        req[0] = OP3F_TA_CMD_GET_SENSOR_INFO;
        st = op3f_ta_exec_locked(d, req, 0, resp);
        if (NT_SUCCESS(st)) {
            UCHAR sw = 0U, sh = 0U;
            ULONG info_rc = 0xFFU;
            (void)op3f_parse_sensor_info(resp, &sw, &sh, &info_rc);
            d->probe.SensorWidth  = sw;
            d->probe.SensorHeight = sh;
            d->probe.TaInfoRc     = info_rc;
        } else {
            d->probe.TaInfoRc = (ULONG)st;
        }

        /* cmd 0x1D: GET_TEMPLATE_STORAGE_TYPE */
        st = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_GET_TEMPLATE_STORAGE, 0U, &rc, &val);
        d->probe.TaModeRc    = NT_SUCCESS(st) ? rc : (ULONG)st;
        d->probe.StorageType = val;

        /* cmd 0x16: GET_TEMPLATE_COUNT */
        st = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_GET_TEMPLATE_COUNT, 0U, &rc, &val);
        d->probe.TaCountRc     = NT_SUCCESS(st) ? rc : (ULONG)st;
        d->probe.TemplateCount = val;

        /* cmd 0x20: SELFTEST (real physical FPC1020 SPI selftest!) */
        if (d->probe.TaInitRc == 0U) {
            st = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_SELFTEST, 0U, &rc, &val);
            d->probe.SelfTestRc     = NT_SUCCESS(st) ? rc : (ULONG)st;
            d->probe.SelfTestResult = val;
        }

        /* CRITICAL COEXISTENCE: re-arm FPC_WAKE_SETUP (0x0C) so op3touch.sys Home IRQ stays live! */
        st = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &rc, &val);
        d->probe.WakeRearmRc = NT_SUCCESS(st) ? rc : (ULONG)st;

        KeSetEvent(&d->ta_mutex, 0U, 0U);
        op3f_bio_ta_leave(d);

        KIRQL irql = KeAcquireSpinLockRaiseToDpc(&d->state_lock);
        d->probe.ProbeDone = 1U;
        if (d->probe.TaInitRc == 0U && d->probe.TaInfoRc == 0U) {
            d->probe.SensorReady = 1U;
            d->probe.Stage       = 4U;
        }
        KeReleaseSpinLock(&d->state_lock, irql);
    } else {
        KIRQL irql = KeAcquireSpinLockRaiseToDpc(&d->state_lock);
        d->probe.ProbeDone = 1U;
        KeReleaseSpinLock(&d->state_lock, irql);
    }

    /* 3. Publish GUID_DEVINTERFACE_BIOMETRIC_READER so WbioSrvc discovers & queries us! */
    if (!d->stop_flag && d->wbdi_registered) {
        NTSTATUS if_st = IoSetDeviceInterfaceState(&d->wbdi_sym, 1U);
        d->probe.WbdiIfRc = if_st;
        if (NT_SUCCESS(if_st)) {
            d->wbdi_enabled = 1U;
            if (d->probe.SensorReady) {
                d->probe.Stage = 5U;
            }
        }
    }

    op3f_log_probe_state(d);
    (void)PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---- WDM IRP Dispatch Handlers ---- */
static NTSTATUS op3f_sync_completion(DEVICE_OBJECT *dev, IRP *irp, PVOID ctx) {
    (void)dev;
    (void)irp;
    KeSetEvent((KEVENT *)ctx, 0U, 0U);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS op3f_forward_sync(OP3F_DEV_EXT *d, IRP *irp) {
    KEVENT ev;
    KeInitializeEvent(&ev, 0U, 0U);
    io_copy_stack_to_next(irp);
    io_set_completion(irp, op3f_sync_completion, &ev);
    NTSTATUS st = IofCallDriver(d->lower_dev, irp);
    if (st == STATUS_PENDING) {
        (void)KeWaitForSingleObject(&ev, 0U, 0U, 0U, 0);
        st = irp->IoStatus.Status;
    }
    return st;
}

static NTSTATUS op3f_dispatch_create_close(DEVICE_OBJECT *dev, IRP *irp) {
    (void)dev;
    irp->IoStatus.Status      = STATUS_SUCCESS;
    irp->IoStatus.Information = 0U;
    IofCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

static NTSTATUS op3f_dispatch_cleanup(DEVICE_OBJECT *dev, IRP *irp) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)dev->DeviceExtension;
    PVOID fo = irp->CurrentStackLocation->FileObject;
    IRP *cancel_irp = 0;

    _Alignas(4) KIRQL ci = 0U;
    IoAcquireCancelSpinLock(&ci);
    if (d->pending_capture_irp &&
        (!fo || d->pending_capture_irp->CurrentStackLocation->FileObject == fo)) {
        cancel_irp = d->pending_capture_irp;
        cancel_irp->CancelRoutine = 0;
        d->pending_capture_irp = 0;
    }
    IoReleaseCancelSpinLock(ci);

    if (cancel_irp) {
        d->capture_cancel_count++;
        d->capture_awaiting_consume = 0U;
        KeSetEvent(&d->capture_cancel_event, 0U, 0U);
        KeSetEvent(&d->capture_wake_event, 0U, 0U);
        cancel_irp->IoStatus.Status      = STATUS_CANCELLED;
        cancel_irp->IoStatus.Information = 0U;
        IofCompleteRequest(cancel_irp, 0);
    }
    /* Handle close/cleanup: cleanly abort any abandoned enrollment & restore Home button! */
    if (d->s2.EnrollActive || d->capture_awaiting_consume) {
        op3f_bio_ta_enter(d);
        (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
        op3f_abort_dangling_enrol_locked(d);
        if (d->tree_dev && d->tree_fo) {
            ULONG wrc = 0U;
            (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &wrc, 0);
        }
        KeSetEvent(&d->ta_mutex, 0U, 0U);
        d->capture_awaiting_consume = 0U;
        op3f_bio_ta_leave(d);
    } else {
        op3f_bio_release_if_idle(d);
    }

    irp->IoStatus.Status      = STATUS_SUCCESS;
    irp->IoStatus.Information = 0U;
    IofCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

/* ---- The Hello key over a restart: Parameters\HelloKey, access for SYSTEM only ----
 * Without it the first touch after every restart failed with WINBIO_E_KEY_NOT_FOUND and Windows asked for the PIN.
 * wbiosrvc keeps the same key in SOFTWARE, protected with the machine's own secrets, so an offline attacker gains nothing. */
static const ULONG k_system_only_sd[] = {
    0x90040001U, 0x00000014U, 0x00000014U, 0x00000000U, 0x00000020U, /* self-relative, protected DACL */
    0x00000101U, 0x05000000U, 0x00000012U,                           /* owner and group S-1-5-18 */
    0x001C0002U, 0x00000001U,                                        /* DACL with one entry */
    0x00140000U, 0x000F003FU,                                        /* allow KEY_ALL_ACCESS */
    0x00000101U, 0x05000000U, 0x00000012U                            /* to S-1-5-18 */
};
_Static_assert(sizeof(k_system_only_sd) == 0x3CU, "security descriptor layout");

static HANDLE reg_open_hello(void) {
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES oa;
    HANDLE hk = 0;
    HANDLE params = reg_open_params();
    if (!params) return 0;
    RtlInitUnicodeString(&path, L"HelloKey");
    op3f_mem_zero(&oa, (ULONG)sizeof(oa));
    oa.Length = (ULONG)sizeof(oa);
    oa.RootDirectory = params;
    oa.ObjectName = &path;
    oa.Attributes = 0x00000240U; /* OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE */
    oa.SecurityDescriptor = (PVOID)k_system_only_sd;
    if (!NT_SUCCESS(ZwCreateKey(&hk, 0x0002001FU /* KEY_READ | KEY_WRITE */, &oa, 0U, 0, 0U, 0))) {
        hk = 0;
    }
    ZwClose(params);
    return hk;
}

/* PASSIVE_LEVEL, before the threads and the device interface exist. */
static void op3f_hello_key_load(OP3F_DEV_EXT *d) {
    struct { ULONG TitleIndex, Type, DataLength; OP3F_HELLO_KEY_STORE Data; ULONG Spare; } v;
    UNICODE_STRING name;
    ULONG n = 0U;
    ULONG loaded = 0U;
    HANDLE hk = reg_open_hello();
    if (hk) {
        RtlInitUnicodeString(&name, L"Key");
        op3f_mem_zero(&v, (ULONG)sizeof(v));
        if (NT_SUCCESS(ZwQueryValueKey(hk, &name, 2U /* KeyValuePartialInformation */, &v, (ULONG)sizeof(v), &n)) &&
            v.Type == 3U /* REG_BINARY */) {
            loaded = op3f_hello_key_import(&d->s2, &v.Data, v.DataLength);
        }
        op3f_mem_zero(&v, (ULONG)sizeof(v));
        ZwClose(hk);
    }
    reg_log_single_dword(L"HelloKeyLoaded", loaded);
}

/* PASSIVE_LEVEL, without ta_mutex. */
static void op3f_hello_key_save(const OP3F_HELLO_KEY_STORE *k) {
    UNICODE_STRING name;
    NTSTATUS st = STATUS_UNSUCCESSFUL;
    HANDLE hk = reg_open_hello();
    if (hk) {
        RtlInitUnicodeString(&name, L"Key");
        st = ZwSetValueKey(hk, &name, 0U, 3U /* REG_BINARY */, (PVOID)k, (ULONG)sizeof(*k));
        ZwFlushKey(hk);
        ZwClose(hk);
    }
    reg_log_single_dword(L"HelloKeySaveRc", (ULONG)st);
}

static NTSTATUS op3f_dispatch_ioctl(DEVICE_OBJECT *dev, IRP *irp) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)dev->DeviceExtension;
    IO_STACK_LOCATION *sl = irp->CurrentStackLocation;
    ULONG code    = sl->Parameters.DeviceIoControl.IoControlCode;
    ULONG in_len  = sl->Parameters.DeviceIoControl.InputBufferLength;
    ULONG out_len = sl->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID buf     = irp->SystemBuffer;

    NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
    ULONG ret_len = 0U;
    BOOLEAN log_this = 0U;

    OP3F_PROBE_STATE snap;
    KIRQL irql = KeAcquireSpinLockRaiseToDpc(&d->state_lock);
    op3f_mem_copy(&snap, &d->probe, (ULONG)sizeof(snap));
    KeReleaseSpinLock(&d->state_lock, irql);

    switch (code) {
    case OP3F_IOCTL_BIOMETRIC_GET_ATTRIBUTES:
        st = op3f_fill_attributes(&snap, buf, out_len, &ret_len);
        d->probe.IoctlGetAttrCount++;
        if (d->probe.IoctlGetAttrCount <= 3U) log_this = 1U;
        break;

    case OP3F_IOCTL_BIOMETRIC_GET_SENSOR_STATUS:
        st = op3f_fill_sensor_status(&snap, buf, out_len, &ret_len);
        d->probe.IoctlGetStatusCount++;
        if (d->probe.IoctlGetStatusCount <= 3U) log_this = 1U;
        break;

    case OP3F_IOCTL_BIOMETRIC_RESET: {
        OP3F_HRESULT hr = OP3F_S_OK;
        if (out_len >= (ULONG)sizeof(OP3F_WINBIO_BLANK_PAYLOAD)) {
            op3f_bio_ta_enter(d);
            (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
            op3f_abort_dangling_enrol_locked(d);
            d->capture_awaiting_consume = 0U;
            ULONG rc = 0xFFU;
            NTSTATUS tst = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_INIT_SENSOR_CFG, 0U, &rc, 0);
            if (!NT_SUCCESS(tst) || rc != 0U) {
                hr = OP3F_WINBIO_E_DEVICE_FAILURE;
            } else {
                d->s2.ActiveSetConfigured = 0U;
                (void)op3f_s2_ensure_active_set(&d->s2, &k_ta_ops, d);
            }
            (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &rc, 0);
            KeSetEvent(&d->ta_mutex, 0U, 0U);
            op3f_bio_ta_leave(d);
        }
        st = op3f_fill_reset_payload(hr, buf, out_len, &ret_len);
        d->probe.IoctlResetCount++;
        if (d->probe.IoctlResetCount <= 3U) log_this = 1U;
        break;
    }

    case OP3F_IOCTL_BIOMETRIC_CALIBRATE: {
        OP3F_HRESULT hr = OP3F_S_OK;
        if (out_len >= (ULONG)sizeof(OP3F_WINBIO_CALIBRATION_INFO)) {
            op3f_bio_ta_enter(d);
            (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
            ULONG rc = 0xFFU, val = 0U;
            NTSTATUS tst = op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_SELFTEST, 0U, &rc, &val);
            if (!NT_SUCCESS(tst) || rc != 0U) {
                hr = OP3F_WINBIO_E_DEVICE_FAILURE;
            }
            (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &rc, 0);
            KeSetEvent(&d->ta_mutex, 0U, 0U);
            op3f_bio_ta_leave(d);
        }
        st = op3f_fill_calibrate_payload(hr, buf, out_len, &ret_len);
        d->probe.IoctlOtherCount++;
        break;
    }

    case OP3F_IOCTL_BIOMETRIC_GET_INDICATOR:
    case OP3F_IOCTL_BIOMETRIC_SET_INDICATOR:
        st = op3f_fill_indicator_payload(OP3F_WINBIO_INDICATOR_OFF, buf, out_len, &ret_len);
        d->probe.IoctlOtherCount++;
        break;

    case OP3F_IOCTL_BIOMETRIC_GET_SUPPORTED_ALGORITHMS:
        st = op3f_fill_supported_algs(buf, out_len, &ret_len);
        d->probe.IoctlOtherCount++;
        break;

    case OP3F_IOCTL_BIOMETRIC_CAPTURE_DATA:
        d->probe.IoctlOtherCount++;
        if (!buf || out_len < 4U) {
            st = STATUS_BUFFER_TOO_SMALL;
        } else if (out_len < (ULONG)sizeof(OP3F_WINBIO_CAPTURE_DATA)) {
            /* FpcSensorAdapter!StartCapture first 4-byte size probe -> synchronous! */
            *(ULONG *)buf = (ULONG)sizeof(OP3F_WINBIO_CAPTURE_DATA);
            ret_len = 4U;
            st = STATUS_SUCCESS;
        } else if (d->stop_flag) {
            st = STATUS_CANCELLED;
        } else {
            /* FpcSensorAdapter!StartCapture REQUIRES STATUS_PENDING -> ERROR_IO_PENDING!
             * Activate bio suppression & clear cancel state BEFORE publishing pending_capture_irp
             * so capture_thread can never observe a delayed wake event after completing the IRP! */
            op3f_bio_set_active(d, 1U);
            KeClearEvent(&d->capture_cancel_event);
            d->capture_cancelled_flag = 0U;

            _Alignas(4) KIRQL ci = 0U;
            IoAcquireCancelSpinLock(&ci);
            if (d->pending_capture_irp != 0) {
                IoReleaseCancelSpinLock(ci);
                op3f_bio_release_if_idle(d);
                st = STATUS_DEVICE_NOT_READY;
                break;
            }
            if (irp->Cancel) {
                IoReleaseCancelSpinLock(ci);
                op3f_bio_release_if_idle(d);
                st = STATUS_CANCELLED;
                break;
            }
            irp->CancelRoutine = op3f_cancel_capture_irp;
            sl->Control |= SL_PENDING_RETURNED;
            d->pending_capture_irp = irp;
            IoReleaseCancelSpinLock(ci);

            KeSetEvent(&d->capture_wake_event, 0U, 0U);
            d->last_ioctl_code = code;
            d->last_ioctl_rc   = STATUS_PENDING;
            return STATUS_PENDING;
        }
        break;

    case OP3F_IOCTL_OP3FPC_GET_PROBE_INFO:
        if (!buf || out_len < (ULONG)sizeof(OP3F_PROBE_STATE)) {
            st = STATUS_BUFFER_TOO_SMALL;
        } else {
            snap.StructSize = (ULONG)sizeof(OP3F_PROBE_STATE);
            op3f_mem_copy(buf, &snap, (ULONG)sizeof(OP3F_PROBE_STATE));
            ret_len = (ULONG)sizeof(OP3F_PROBE_STATE);
            st = STATUS_SUCCESS;
        }
        d->probe.IoctlOtherCount++;
        break;

    case OP3F_IOCTL_OP3FPC_SEND_TA_CMD:
        if (!buf || in_len < (ULONG)sizeof(OP3F_TA_PROXY_IN) || out_len < (ULONG)sizeof(OP3F_TA_PROXY_OUT)) {
            st = STATUS_BUFFER_TOO_SMALL;
        } else {
            OP3F_TA_PROXY_IN req_copy;
            op3f_mem_copy(&req_copy, buf, (ULONG)sizeof(req_copy));
            if (!op3f_cmd_allowed_for_proxy(req_copy.CmdId)) {
                st = STATUS_INVALID_PARAMETER;
            } else {
                OP3F_TA_PROXY_OUT *outp = (OP3F_TA_PROXY_OUT *)buf;
                op3f_mem_zero(outp, (ULONG)sizeof(*outp));
                req_copy.ReqWords[0] = req_copy.CmdId;

                op3f_bio_ta_enter(d);
                (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
                NTSTATUS tst = op3f_tree_open_locked(d);
                if (NT_SUCCESS(tst)) {
                    tst = op3f_ta_exec_locked(d, req_copy.ReqWords, outp->ReqWordsOut, outp->RespWordsOut);
                    outp->TaStatus = (req_copy.CmdId == OP3F_TA_CMD_GET_SENSOR_INFO)
                        ? outp->RespWordsOut[2]
                        : outp->RespWordsOut[1];
                    if ((req_copy.Flags & OP3F_PROXY_FLAG_REARM_WAKE) != 0U) {
                        ULONG wrc = 0U;
                        (void)op3f_ta_simple_cmd_locked(d, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &wrc, 0);
                    }
                }
                KeSetEvent(&d->ta_mutex, 0U, 0U);
                op3f_bio_ta_leave(d);

                outp->TreeStatus = tst;
                ret_len = (ULONG)sizeof(OP3F_TA_PROXY_OUT);
                st = STATUS_SUCCESS;
            }
        }
        d->probe.IoctlOtherCount++;
        break;

    case OP3F_IOCTL_HP_FPC_TZ_BRIDGE: {
        /* Stage-2 live HP FpcEngineAdapter.dll 0x00442014 <-> OP3 fpctzapp.mbn translator */
        d->hp_bridge_count++;
        d->hp_bridge_in_len  = in_len;
        d->hp_bridge_out_len = out_len;
        if (buf && in_len >= 4U) d->hp_bridge_word0 = ((const ULONG *)buf)[0];
        if (buf && in_len >= 8U) d->hp_bridge_word1 = ((const ULONG *)buf)[1];

        ULONG prev_enrol = d->s2.EnrolCompleteCount;
        ULONG prev_match = d->s2.IdentifyMatchCount;
        ULONG prev_save  = d->s2.DbSaveCount;
        ULONG prev_load  = d->s2.DbLoadCount;
        ULONG br_target  = (buf && in_len >= 4U) ? ((const ULONG *)buf)[0] : 0U;
        ULONG br_cmd     = (buf && in_len >= 8U) ? ((const ULONG *)buf)[1] : 0U;

        /* Suppress Home button during ALL HP bridge TA calls (Targets 1/4/9/10)! */
        if (br_target == OP3F_HP_TARGET_BIO && br_cmd == OP3F_HP_CMD_BIO_BEGIN_ENROL) {
            d->need_finger_lift = 0U;
            d->capture_awaiting_consume = 0U;
        }
        op3f_bio_ta_enter(d);

        (void)KeWaitForSingleObject(&d->ta_mutex, 0U, 0U, 0U, 0);
        NTSTATUS tst = op3f_tree_open_locked(d);
        if (NT_SUCCESS(tst)) {
            st = op3f_hp_bridge_dispatch(&d->s2, &k_ta_ops, d, buf, in_len, buf, out_len, &ret_len);
        } else {
            st = tst;
            ret_len = 0U;
        }
        OP3F_HELLO_KEY_STORE new_key;
        BOOLEAN save_key = op3f_hello_key_export(&d->s2, &new_key);
        KeSetEvent(&d->ta_mutex, 0U, 0U);
        if (save_key) {
            op3f_hello_key_save(&new_key);
            op3f_mem_zero(&new_key, (ULONG)sizeof(new_key));
        }

        /* Release capture_awaiting_consume after ENROL / END_ENROL / IDENTIFY / DEINIT */
        if ((br_target == OP3F_HP_TARGET_BIO &&
             (br_cmd == OP3F_HP_CMD_BIO_ENROL ||
              br_cmd == OP3F_HP_CMD_BIO_END_ENROL ||
              br_cmd == OP3F_HP_CMD_BIO_IDENTIFY)) ||
            (br_target == OP3F_HP_TARGET_LIFECYCLE && br_cmd == OP3F_HP_CMD_LIFE_DEINIT)) {
            d->capture_awaiting_consume = 0U;
        }
        op3f_bio_ta_leave(d);

        if (d->hp_bridge_count <= 12U ||
            !NT_SUCCESS(st) ||
            d->s2.BridgeLastStatus < 0 ||
            d->s2.EnrolBeginCount <= 2U ||
            d->s2.EnrolCompleteCount != prev_enrol ||
            d->s2.IdentifyMatchCount != prev_match ||
            d->s2.DbSaveCount != prev_save ||
            d->s2.DbLoadCount != prev_load) {
            log_this = 1U;
        }
        d->probe.IoctlOtherCount++;
        break;
    }

    default:
        d->probe.IoctlOtherCount++;
        st = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }

    d->last_ioctl_code = code;
    d->last_ioctl_rc   = st;
    if (log_this) {
        op3f_log_probe_state(d);
    }

    irp->IoStatus.Status      = st;
    irp->IoStatus.Information = ret_len;
    IofCompleteRequest(irp, 0);
    return st;
}

static void op3f_stop_hw(OP3F_DEV_EXT *d) {
    /* Unregister display-state power callback FIRST before tearing down threads/events! */
    if (d->disp_cb_handle) {
        (void)PoUnregisterPowerSettingCallback(d->disp_cb_handle);
        d->disp_cb_handle = 0;
    }
    d->stop_flag = 1U;
    d->display_on = 1U;
    __asm__ volatile("dsb sy" ::: "memory");
    KeSetEvent(&d->stop_event, 0U, 0U);
    KeSetEvent(&d->display_on_event, 0U, 0U);
    KeSetEvent(&d->capture_cancel_event, 0U, 0U);
    KeSetEvent(&d->capture_wake_event, 0U, 0U);

    /* Cancel any pending capture IRP cleanly before joining threads */
    IRP *cancel_irp = 0;
    _Alignas(4) KIRQL ci = 0U;
    IoAcquireCancelSpinLock(&ci);
    if (d->pending_capture_irp) {
        cancel_irp = d->pending_capture_irp;
        cancel_irp->CancelRoutine = 0;
        d->pending_capture_irp = 0;
    }
    IoReleaseCancelSpinLock(ci);
    if (cancel_irp) {
        cancel_irp->IoStatus.Status      = STATUS_CANCELLED;
        cancel_irp->IoStatus.Information = 0U;
        IofCompleteRequest(cancel_irp, 0);
    }

    if (d->capture_thread_obj) {
        (void)KeWaitForSingleObject(d->capture_thread_obj, 0U, 0U, 0U, 0);
        ObfDereferenceObject(d->capture_thread_obj);
        d->capture_thread_obj = 0;
    }
    if (d->probe_thread_obj) {
        (void)KeWaitForSingleObject(d->probe_thread_obj, 0U, 0U, 0U, 0);
        ObfDereferenceObject(d->probe_thread_obj);
        d->probe_thread_obj = 0;
    }
    if (d->wbdi_enabled) {
        (void)IoSetDeviceInterfaceState(&d->wbdi_sym, 0U);
        d->wbdi_enabled = 0U;
    }
    if (d->wbdi_registered) {
        RtlFreeUnicodeString(&d->wbdi_sym);
        op3f_mem_zero(&d->wbdi_sym, (ULONG)sizeof(d->wbdi_sym));
        d->wbdi_registered = 0U;
    }
    op3f_stage2_cleanup(&d->s2, &k_ta_ops, d);
    d->capture_awaiting_consume = 0U;
    op3f_bio_set_active(d, 0U);
    if (d->bio_cb_obj) {
        ObfDereferenceObject(d->bio_cb_obj);
        d->bio_cb_obj = 0;
    }
    if (d->tree_fo) {
        ObfDereferenceObject(d->tree_fo);
        d->tree_fo  = 0;
        d->tree_dev = 0;
    }
    d->hw_started = 0U;
}

static NTSTATUS op3f_start_hw(OP3F_DEV_EXT *d) {
    if (d->hw_started) return STATUS_SUCCESS;

    /* Open/create shared \Callback\Op3FpcBioActive to suppress op3touch.sys Home during bio sessions.
     * MUST pass OBJ_CASE_INSENSITIVE | OBJ_PERMANENT (0x50) — proven in retail ntoskrnl!ExCreateCallback
     * (0x8387E8 ZwClose + ObpDeleteNameCheck 0x697626): without OBJ_PERMANENT, the name is unlinked
     * before ExCreateCallback returns, causing each driver to get a separate disconnected object! */
    if (!d->bio_cb_obj) {
        UNICODE_STRING cb_name;
        OBJECT_ATTRIBUTES cb_oa;
        RtlInitUnicodeString(&cb_name, L"\\Callback\\Op3FpcBioActive");
        op3f_mem_zero(&cb_oa, (ULONG)sizeof(cb_oa));
        cb_oa.Length = (ULONG)sizeof(cb_oa);
        cb_oa.ObjectName = &cb_name;
        cb_oa.Attributes = 0x00000050U; /* OBJ_CASE_INSENSITIVE | OBJ_PERMANENT */
        (void)ExCreateCallback(&d->bio_cb_obj, &cb_oa, 1U /* Create */, 1U /* AllowMultiple */);
    }

    /* Register GUID_DEVINTERFACE_BIOMETRIC_READER (enabled after probe completes!) */
    NTSTATUS if_st = IoRegisterDeviceInterface(d->pdo, &k_guid_wbdi_reader, 0, &d->wbdi_sym);
    d->probe.WbdiIfRc = if_st;
    if (NT_SUCCESS(if_st)) {
        d->wbdi_registered = 1U;
    }

    d->probe.Stage         = 3U;
    d->probe.ProtocolStage = 2U;
    d->stop_flag           = 0U;
    d->display_on          = 1U;
    KeInitializeEvent(&d->stop_event,           0U /* NotificationEvent */, 0U);
    KeInitializeEvent(&d->display_on_event,     0U /* NotificationEvent */, 1U /* Signaled */);
    KeInitializeEvent(&d->ta_mutex,             1U /* SynchronizationEvent */, 1U /* Signaled */);
    KeInitializeEvent(&d->bio_cb_mutex,         1U /* SynchronizationEvent */, 1U /* Signaled */);
    KeInitializeEvent(&d->capture_wake_event,   1U /* SynchronizationEvent */, 0U);
    KeInitializeEvent(&d->capture_cancel_event, 0U /* NotificationEvent */, 0U);

    op3f_hello_key_load(d);

    if (!d->disp_cb_handle) {
        d->disp_cb_rc = PoRegisterPowerSettingCallback(
            d->fdo,
            &k_guid_console_display_state,
            op3f_disp_power_cb,
            d,
            &d->disp_cb_handle);
        reg_log_single_dword(L"DispCbRc", (ULONG)d->disp_cb_rc);
    }

    HANDLE th = 0;
    NTSTATUS ts = PsCreateSystemThread(&th, 0x001F03FFU, 0, 0, 0, op3f_probe_thread, d);
    if (NT_SUCCESS(ts) && th) {
        (void)ObReferenceObjectByHandle(th, 0x00100000U, 0, 0U, &d->probe_thread_obj, 0);
        ZwClose(th);
    }

    HANDLE cth = 0;
    NTSTATUS cts = PsCreateSystemThread(&cth, 0x001F03FFU, 0, 0, 0, op3f_capture_thread, d);
    if (NT_SUCCESS(cts) && cth) {
        (void)ObReferenceObjectByHandle(cth, 0x00100000U, 0, 0U, &d->capture_thread_obj, 0);
        ZwClose(cth);
    }

    reg_log_single_dword(L"Stage", 3U);
    d->hw_started = 1U;
    return STATUS_SUCCESS;
}

static NTSTATUS op3f_dispatch_pnp(DEVICE_OBJECT *dev, IRP *irp) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)dev->DeviceExtension;
    UCHAR minor = irp->CurrentStackLocation->MinorFunction;

    switch (minor) {
    case IRP_MN_START_DEVICE: {
        NTSTATUS st = op3f_forward_sync(d, irp);
        if (NT_SUCCESS(st)) {
            st = op3f_start_hw(d);
        }
        irp->IoStatus.Status = st;
        IofCompleteRequest(irp, 0);
        return st;
    }

    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_STOP_DEVICE:
        irp->IoStatus.Status = STATUS_SUCCESS;
        io_skip_stack(irp);
        return IofCallDriver(d->lower_dev, irp);

    case IRP_MN_SURPRISE_REMOVAL:
        op3f_stop_hw(d);
        irp->IoStatus.Status = STATUS_SUCCESS;
        io_skip_stack(irp);
        return IofCallDriver(d->lower_dev, irp);

    case IRP_MN_REMOVE_DEVICE: {
        op3f_stop_hw(d);
        irp->IoStatus.Status = STATUS_SUCCESS;
        io_skip_stack(irp);
        NTSTATUS st = IofCallDriver(d->lower_dev, irp);
        if (d->lower_dev) {
            IoDetachDevice(d->lower_dev);
            d->lower_dev = 0;
        }
        IoDeleteDevice(dev);
        return st;
    }

    default:
        io_skip_stack(irp);
        return IofCallDriver(d->lower_dev, irp);
    }
}

static NTSTATUS op3f_dispatch_power(DEVICE_OBJECT *dev, IRP *irp) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)dev->DeviceExtension;
    PoStartNextPowerIrp(irp);
    io_skip_stack(irp);
    return PoCallDriver(d->lower_dev, irp);
}

static NTSTATUS op3f_dispatch_sysctrl(DEVICE_OBJECT *dev, IRP *irp) {
    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)dev->DeviceExtension;
    io_skip_stack(irp);
    return IofCallDriver(d->lower_dev, irp);
}

static NTSTATUS op3f_add_device(DRIVER_OBJECT *drv, DEVICE_OBJECT *pdo) {
    DEVICE_OBJECT *fdo = 0;
    NTSTATUS st = IoCreateDevice(
        drv,
        (ULONG)sizeof(OP3F_DEV_EXT),
        0,
        FILE_DEVICE_BIOMETRIC,
        FILE_DEVICE_SECURE_OPEN,
        1U, /* Exclusive = TRUE (WBDI contract + wbiosrvc SPDRP_EXCLUSIVE) */
        &fdo);
    if (!NT_SUCCESS(st) || !fdo) {
        return NT_SUCCESS(st) ? STATUS_INSUFFICIENT_RESOURCES : st;
    }

    OP3F_DEV_EXT *d = (OP3F_DEV_EXT *)fdo->DeviceExtension;
    op3f_mem_zero(d, (ULONG)sizeof(*d));
    op3f_stage2_init(&d->s2);
    d->fdo = fdo;
    d->pdo = pdo;
    d->probe.StructSize    = (ULONG)sizeof(OP3F_PROBE_STATE);
    d->probe.Stage         = 2U;
    d->probe.ProtocolStage = 2U;
    d->probe.TaInitRc      = 0xFFU;
    d->probe.TaInfoRc      = 0xFFU;
    d->probe.TaModeRc      = 0xFFU;
    d->probe.TaCountRc     = 0xFFU;
    d->probe.SelfTestRc    = 0xFFU;
    d->probe.WakeRearmRc   = 0xFFU;
    d->display_on          = 1U;
    d->disp_cb_rc          = STATUS_NOT_SUPPORTED;
    KeInitializeSpinLock(&d->state_lock);
    KeInitializeEvent(&d->stop_event,           0U, 0U);
    KeInitializeEvent(&d->display_on_event,     0U, 1U);
    KeInitializeEvent(&d->ta_mutex,             1U, 1U);
    KeInitializeEvent(&d->bio_cb_mutex,         1U, 1U);
    KeInitializeEvent(&d->capture_wake_event,   1U, 0U);
    KeInitializeEvent(&d->capture_cancel_event, 0U, 0U);

    d->lower_dev = IoAttachDeviceToDeviceStack(fdo, pdo);
    if (!d->lower_dev) {
        IoDeleteDevice(fdo);
        return STATUS_NO_SUCH_DEVICE;
    }

    fdo->Flags |= DO_BUFFERED_IO;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;

    reg_log_single_dword(L"Stage", 2U);
    return STATUS_SUCCESS;
}

static void op3f_unload(DRIVER_OBJECT *drv) {
    (void)drv;
}

NTSTATUS DriverEntry(DRIVER_OBJECT *drv, UNICODE_STRING *reg_path) {
    (void)reg_path;
    drv->DriverUnload                   = op3f_unload;
    drv->DriverExtension->AddDevice     = op3f_add_device;
    drv->MajorFunction[IRP_MJ_CREATE]         = op3f_dispatch_create_close;
    drv->MajorFunction[IRP_MJ_CLOSE]          = op3f_dispatch_create_close;
    drv->MajorFunction[IRP_MJ_CLEANUP]        = op3f_dispatch_cleanup;
    drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = op3f_dispatch_ioctl;
    drv->MajorFunction[IRP_MJ_POWER]          = op3f_dispatch_power;
    drv->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = op3f_dispatch_sysctrl;
    drv->MajorFunction[IRP_MJ_PNP]            = op3f_dispatch_pnp;

    reg_log_single_dword(L"Stage", 1U);
    return STATUS_SUCCESS;
}
