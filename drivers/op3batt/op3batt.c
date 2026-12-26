/*
 * op3batt.sys — Native ARM32 Windows 10 Mobile WDM Battery Miniclass Driver
 * for OnePlus 3 (MSM8996: TI BQ27541 Fuel Gauge + PMI8994 SMBCHG/FG Telemetry
 * + Two-Tier Physical RGB Charging LED).
 *
 * Battery / Charger / Fuel-Gauge hardware telemetry is strictly 100% READ-ONLY:
 *  - Primary fuel gauge : TI BQ27541 @ 7-bit I2C 0x55 on BLSP1 QUP6 (0x0757A000)
 *  - Charger / online   : PMI8994 SMBCHG_CHGR (PPID 0x0210), SMBCHG_BAT_IF (0x0212),
 *                         SMBCHG_MISC (0x0216) via read-only SPMI Observer
 *  - Fallback gauge     : PMI8994 FG_SOC (PPID 0x0240) via read-only SPMI Observer
 *  - Zero access to PPID 0x0213 (USBIN) or 0x02A3 (MPP4 button LED, op3touch.sys)
 *  - Zero access to 0x0400A000 (TZ XPU SPMI Owner Table)
 *  - Zero charger, VREG, or fuel-gauge register writes; stock OP3 3000 mAh limits
 *
 * Physical top-left RGB charging LED (v3 two-tier, strictly transition-gated):
 *  - Tier 1: HWN0 (ACPI\QCOM24A3\0) IOCTL_HWN_SET_STATE (0x00228000)
 *  - Tier 2: Direct PMI8994 SPMI CHNLS fallback ONLY on verified LED PPIDs
 *            0x03B1 (LPG1 Blue), 0x03B2 (LPG2 Green), 0x03B3 (LPG3 Red),
 *            and 0x03D0 (RGB_LED) if Tier 1 returns an error.
 *
 * All WDM & BATTC.SYS ABI offsets binary-verified against retail W10M
 * 10.0.14393.953 ARM32 (battc.sys, CmBatt.sys, battfltr.sys, op3touch.sys).
 */

#include <stdint.h>
#include "op3batt_logic.h"

typedef int32_t  NTSTATUS;
typedef uint8_t  BOOLEAN;
typedef uint8_t  UCHAR;
typedef uint16_t USHORT;
typedef uint16_t WCHAR;
typedef uint32_t ULONG;
typedef int32_t  LONG;
typedef uint32_t KIRQL;
typedef uint32_t KSPIN_LOCK;
typedef uint64_t ULONGLONG;
typedef int64_t  LONGLONG;
typedef void    *PVOID;
typedef void    *HANDLE;

#define STATUS_SUCCESS                  ((NTSTATUS)0x00000000L)
#define STATUS_WAIT_1                   ((NTSTATUS)0x00000001L)
#define STATUS_PENDING                  ((NTSTATUS)0x00000103L)
#define STATUS_UNSUCCESSFUL             ((NTSTATUS)0xC0000001L)
#define STATUS_NO_SUCH_DEVICE           ((NTSTATUS)0xC000000EL)
#define STATUS_INVALID_DEVICE_REQUEST   ((NTSTATUS)0xC0000010L)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xC0000016L)
#define STATUS_BUFFER_TOO_SMALL         ((NTSTATUS)0xC0000023L)
#define STATUS_INSUFFICIENT_RESOURCES   ((NTSTATUS)0xC000009AL)
#define STATUS_NOT_SUPPORTED            ((NTSTATUS)0xC00000BBL)
#define STATUS_IO_DEVICE_ERROR          ((NTSTATUS)0xC0000185L)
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

#define FILE_DEVICE_BATTERY             0x00000029U
#define FILE_DEVICE_SECURE_OPEN         0x00000100U
#define DO_BUFFERED_IO                  0x00000004U
#define DO_DEVICE_INITIALIZING          0x00000080U
#define PAGE_READONLY_NOCACHE           0x00000202U
#define PAGE_READWRITE_NOCACHE          0x00000204U

/* ---- Minimal binary-verified ARM32 WDM structures (matching op3touch.c & CmBatt.sys) ---- */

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
    ULONG raw[4]; /* 16 bytes, 4-byte aligned for ARMv7 STRD/LDREX in KeInitializeEvent */
} KEVENT;
_Static_assert(sizeof(KEVENT) == 16U && _Alignof(KEVENT) == 4U, "KEVENT must be 16B and 4B-aligned");

struct _DEVICE_OBJECT;
struct _DRIVER_OBJECT;
struct _IRP;

typedef NTSTATUS (*PDRIVER_DISPATCH)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef NTSTATUS (*PDRIVER_ADD_DEVICE)(struct _DRIVER_OBJECT *, struct _DEVICE_OBJECT *);
typedef void     (*PDRIVER_UNLOAD)(struct _DRIVER_OBJECT *);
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

/* ARM32 IO_STACK_LOCATION: sizeof == 0x28 */
typedef struct _IO_STACK_LOCATION {
    UCHAR  MajorFunction;                   /* +0x00 */
    UCHAR  MinorFunction;                   /* +0x01 */
    UCHAR  Flags;                           /* +0x02 */
    UCHAR  Control;                         /* +0x03 */
    ULONG  pad_align;                       /* +0x04 */
    ULONG  Parameters[4];                   /* +0x08..+0x17 */
    DEVICE_OBJECT         *DeviceObject;    /* +0x18 */
    PVOID                  FileObject;      /* +0x1C */
    PIO_COMPLETION_ROUTINE CompletionRoutine;/* +0x20 */
    PVOID                  Context;         /* +0x24 */
} IO_STACK_LOCATION;

typedef struct _IRP {
    uint8_t            pad0[0x18];
    IO_STATUS_BLOCK    IoStatus;            /* +0x18 */
    UCHAR              RequestorMode;       /* +0x20 */
    BOOLEAN            PendingReturned;     /* +0x21 */
    int8_t             StackCount;          /* +0x22 */
    int8_t             CurrentLocation;     /* +0x23 */
    uint8_t            pad1[0x60 - 0x24];
    IO_STACK_LOCATION *CurrentStackLocation;/* +0x60 */
} IRP;

/* ---- Binary-verified ARM32 BATTC.SYS miniport interface (battc!0x16030 & CmBatt!0x179c8) ---- */
typedef NTSTATUS (*BCLASS_QUERY_TAG)(PVOID Context, ULONG *BatteryTag);
typedef NTSTATUS (*BCLASS_QUERY_INFORMATION)(
    PVOID Context,
    ULONG BatteryTag,
    OP3B_QUERY_INFO_LEVEL Level,
    LONG  AtRate,
    PVOID Buffer,
    ULONG BufferLength,
    ULONG *ReturnedLength);
typedef NTSTATUS (*BCLASS_SET_INFORMATION)(PVOID Context, ULONG BatteryTag, ULONG Level, PVOID Buffer);
typedef NTSTATUS (*BCLASS_QUERY_STATUS)(PVOID Context, ULONG BatteryTag, OP3B_BATTERY_STATUS *Status);
typedef NTSTATUS (*BCLASS_SET_STATUS_NOTIFY)(PVOID Context, ULONG BatteryTag, OP3B_BATTERY_NOTIFY *Notify);
typedef NTSTATUS (*BCLASS_DISABLE_STATUS_NOTIFY)(PVOID Context);

typedef struct {
    USHORT                       MajorVersion;        /* +0x00 = 1 */
    USHORT                       MinorVersion;        /* +0x02 = 1 */
    PVOID                        Context;             /* +0x04 */
    BCLASS_QUERY_TAG             QueryTag;            /* +0x08 */
    BCLASS_QUERY_INFORMATION     QueryInformation;    /* +0x0C */
    BCLASS_SET_INFORMATION       SetInformation;      /* +0x10 (NULL ok) */
    BCLASS_QUERY_STATUS          QueryStatus;         /* +0x14 */
    BCLASS_SET_STATUS_NOTIFY     SetStatusNotify;     /* +0x18 */
    BCLASS_DISABLE_STATUS_NOTIFY DisableStatusNotify; /* +0x1C */
    DEVICE_OBJECT               *Pdo;                 /* +0x20 */
    UNICODE_STRING              *DeviceName;          /* +0x24 (NULL ok) */
    DEVICE_OBJECT               *Fdo;                 /* +0x28 */
} BATTERY_MINIPORT_INFO_V1_1;

_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28U, "IO_STACK_LOCATION must be 0x28 on ARM32");
_Static_assert(__builtin_offsetof(IRP, IoStatus) == 0x18U, "IRP.IoStatus must be +0x18");
_Static_assert(__builtin_offsetof(IRP, CurrentStackLocation) == 0x60U, "IRP.CurrentStackLocation must be +0x60");
_Static_assert(sizeof(BATTERY_MINIPORT_INFO_V1_1) == 0x2CU, "BATTERY_MINIPORT_INFO_V1_1 must be 0x2C");
_Static_assert(__builtin_offsetof(BATTERY_MINIPORT_INFO_V1_1, Pdo) == 0x20U, "Pdo must be +0x20");
_Static_assert(__builtin_offsetof(BATTERY_MINIPORT_INFO_V1_1, Fdo) == 0x28U, "Fdo must be +0x28");

typedef struct {
    ULONG  Data1;
    USHORT Data2;
    USHORT Data3;
    UCHAR  Data4[8];
} OP3B_GUID;
_Static_assert(sizeof(OP3B_GUID) == 16U, "GUID must be 16 bytes");

/* {6B2A25E2-AAF5-482C-99A5-6205CDCC176A} — GUID_DEVINTERFACE_HWN_LED */
static const OP3B_GUID k_guid_hwn_led = {
    0x6B2A25E2U, 0xAAF5U, 0x482CU,
    { 0x99U, 0xA5U, 0x62U, 0x05U, 0xCDU, 0xCCU, 0x17U, 0x6AU }
};

/* {6FE69556-704A-47A0-8F24-C28D936FDA47} — GUID_CONSOLE_DISPLAY_STATE (0=Off, 1=On, 2=Dimmed) */
static const OP3B_GUID k_guid_console_display_state = {
    0x6FE69556U, 0x704AU, 0x47A0U,
    { 0x8FU, 0x24U, 0xC2U, 0x8DU, 0x93U, 0x6FU, 0xDAU, 0x47U }
};

typedef NTSTATUS (*PPOWER_SETTING_CALLBACK)(const OP3B_GUID *, PVOID, ULONG, PVOID);

/* ---- Kernel / HAL / BATTC imports ---- */
__declspec(dllimport) NTSTATUS IoCreateDevice(DRIVER_OBJECT *, ULONG, UNICODE_STRING *, ULONG, ULONG, BOOLEAN, DEVICE_OBJECT **);
__declspec(dllimport) DEVICE_OBJECT *IoAttachDeviceToDeviceStack(DEVICE_OBJECT *, DEVICE_OBJECT *);
__declspec(dllimport) void     IoDetachDevice(DEVICE_OBJECT *);
__declspec(dllimport) void     IoDeleteDevice(DEVICE_OBJECT *);
__declspec(dllimport) NTSTATUS IoGetDeviceInterfaces(const OP3B_GUID *, DEVICE_OBJECT *, ULONG, WCHAR **);
__declspec(dllimport) NTSTATUS IoGetDeviceObjectPointer(UNICODE_STRING *, ULONG, PVOID *, DEVICE_OBJECT **);
__declspec(dllimport) IRP     *IoBuildDeviceIoControlRequest(ULONG, DEVICE_OBJECT *, PVOID, ULONG, PVOID, ULONG, BOOLEAN, KEVENT *, IO_STATUS_BLOCK *);
__declspec(dllimport) NTSTATUS IofCallDriver(DEVICE_OBJECT *, IRP *);
__declspec(dllimport) void     IofCompleteRequest(IRP *, int8_t);
__declspec(dllimport) void     ExFreePool(PVOID);
__declspec(dllimport) void     PoStartNextPowerIrp(IRP *);
__declspec(dllimport) NTSTATUS PoCallDriver(DEVICE_OBJECT *, IRP *);
__declspec(dllimport) NTSTATUS PoRegisterPowerSettingCallback(DEVICE_OBJECT *, const OP3B_GUID *, PPOWER_SETTING_CALLBACK, PVOID, PVOID *);
__declspec(dllimport) NTSTATUS PoUnregisterPowerSettingCallback(PVOID);
__declspec(dllimport) void     KeInitializeSpinLock(KSPIN_LOCK *);
__declspec(dllimport) KIRQL    KeAcquireSpinLockRaiseToDpc(KSPIN_LOCK *);
__declspec(dllimport) void     KeReleaseSpinLock(KSPIN_LOCK *, KIRQL);
__declspec(dllimport) void     KeInitializeEvent(KEVENT *, ULONG, BOOLEAN);
__declspec(dllimport) ULONG    KeSetEvent(KEVENT *, ULONG, BOOLEAN);
__declspec(dllimport) NTSTATUS KeWaitForSingleObject(PVOID, ULONG, UCHAR, BOOLEAN, LONGLONG *);
__declspec(dllimport) NTSTATUS KeWaitForMultipleObjects(ULONG, PVOID *, ULONG, ULONG, UCHAR, BOOLEAN, LONGLONG *, PVOID);
__declspec(dllimport) NTSTATUS PsCreateSystemThread(HANDLE *, ULONG, PVOID, HANDLE, PVOID, void (*)(PVOID), PVOID);
__declspec(dllimport) NTSTATUS PsTerminateSystemThread(NTSTATUS);
__declspec(dllimport) NTSTATUS ObReferenceObjectByHandle(HANDLE, ULONG, PVOID, UCHAR, PVOID *, PVOID);
__declspec(dllimport) void     ObfDereferenceObject(PVOID);
__declspec(dllimport) NTSTATUS ZwClose(HANDLE);
__declspec(dllimport) PVOID    MmMapIoSpaceEx(ULONGLONG, ULONG, ULONG);
__declspec(dllimport) void     MmUnmapIoSpace(PVOID, ULONG);
__declspec(dllimport) void     KeStallExecutionProcessor(ULONG);
__declspec(dllimport) void     RtlInitUnicodeString(UNICODE_STRING *, const WCHAR *);
__declspec(dllimport) NTSTATUS ZwCreateKey(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, ULONG, UNICODE_STRING *, ULONG, ULONG *);
__declspec(dllimport) NTSTATUS ZwSetValueKey(HANDLE, UNICODE_STRING *, ULONG, ULONG, PVOID, ULONG);
__declspec(dllimport) NTSTATUS ZwFlushKey(HANDLE);

__declspec(dllimport) NTSTATUS BatteryClassInitializeDevice(BATTERY_MINIPORT_INFO_V1_1 *, PVOID *);
__declspec(dllimport) NTSTATUS BatteryClassIoctl(PVOID, IRP *);
__declspec(dllimport) NTSTATUS BatteryClassStatusNotify(PVOID);
__declspec(dllimport) NTSTATUS BatteryClassUnload(PVOID);

/* ---- Hardware addresses (verified from OP3 DTB & MSM8996 clock/pinctrl kernel headers) ---- */
#define OP3B_GCC_PHYS                   0x00300000ULL
#define OP3B_GCC_SIZE                   0x00054000U
#define OP3B_GCC_BLSP1_AHB_CBCR         0x17004U
#define OP3B_GCC_BLSP1_QUP6_I2C_CBCR    0x23008U
#define OP3B_GCC_BLSP1_QUP6_I2C_RCGR    0x23020U
#define OP3B_GCC_BRANCH_ENA_VOTE        0x52004U /* bit 17 = BLSP1 AHB */

#define OP3B_TLMM_GPIO27_PHYS           0x0102B000ULL /* pin n is at 0x01010000 + n * 0x1000: GPIO 27 here, GPIO 28 at 0x0102C000 */
#define OP3B_TLMM_GPIO27_28_SIZE        0x00002000U
#define OP3B_TLMM_I2C6_CFG              0x0000000FU /* FUNC=3 (blsp_i2c6), 2mA, pull-up: what the stock kernel sets */
#define OP3B_TLMM_FUNC_MASK             0x0000003CU

#define OP3B_QUP6_PHYS                  0x0757A000ULL /* BLSP1 QUP6 (TI BQ27541 @ 0x55) */
#define OP3B_QUP6_SIZE                  0x00001000U

#define QUP_CONFIG                      0x000U
#define QUP_STATE                       0x004U
#define QUP_IO_MODE                     0x008U
#define QUP_SW_RESET                    0x00CU
#define QUP_OPERATIONAL                 0x018U
#define QUP_ERROR_FLAGS_EN              0x020U
#define QUP_OPERATIONAL_MASK            0x028U
#define QUP_OUT_FIFO                    0x110U
#define QUP_MX_WRITE_CNT                0x150U
#define QUP_MX_READ_CNT                 0x208U
#define QUP_IN_FIFO                     0x218U
#define QUP_I2C_CLK_CTL                 0x400U
#define QUP_I2C_STATUS                  0x404U
#define QUP_I2C_MASTER_GEN              0x408U

#define QUP_STATE_VALID                 (1U << 2)
#define QUP_RUN                         1U
#define QUP_PAUSE                       3U
#define QUP_REPACK_EN                   ((1U << 15) | (1U << 14))
#define OUT_NOT_EMPTY                   (1U << 4)
#define IN_NOT_EMPTY                    (1U << 5)
#define TAG_START                       (1U << 8)
#define TAG_DATA                        (2U << 8)
#define TAG_STOP                        (3U << 8)
#define TAG_REC                         (4U << 8)
#define I2C_STATUS_ERRMASK              0x038000FCU
#define QUP_I2C_CLK_100KHZ              ((3U << 8) | 93U) /* 19.2 MHz -> 100 kHz */

/* ---- MSM8996 SPMI PMIC Arbiter v2 (ZERO 0x0400A000; CHNLS strictly LED-only) ---- */
#define OP3B_SPMI_CORE_PHYS             0x0400F000ULL
#define OP3B_SPMI_CORE_SIZE             0x00001000U
#define OP3B_SPMI_CHNLS_PHYS            0x04400000ULL /* Mapped ONLY for verified LED PPIDs 0x03B1..0x03B3, 0x03D0 */
#define OP3B_SPMI_OBSRVR_PHYS           0x04C00000ULL
#define OP3B_SPMI_APID_STRIDE           0x00008000ULL
#define OP3B_SPMI_CH_MAP_SIZE           0x00001000U
#define OP3B_SPMI_VERSION_V2_MIN        0x20010000U
#define OP3B_SPMI_REG_CHNL(apid)        (0x800U + 4U * (apid))
#define OP3B_SPMI_MAX_APIDS             512U

#define OP3B_SPMI_CH_CMD                0x00U
#define OP3B_SPMI_CH_STATUS             0x08U
#define OP3B_SPMI_CH_WDATA0             0x10U
#define OP3B_SPMI_CH_RDATA0             0x18U
#define OP3B_SPMI_OP_EXT_WRITEL         0U
#define OP3B_SPMI_OP_EXT_READL          1U
#define OP3B_SPMI_STATUS_DONE           (1U << 0)
#define OP3B_SPMI_STATUS_ERR_MASK       0x0EU
#define OP3B_SPMI_POLL_MAX_US           100U
#define OP3B_SPMI_REG_PERPH_TYPE        0x04U
#define OP3B_SPMI_REG_PERPH_SUBTYPE     0x05U
#define OP3B_APID_INVALID               0xFFFFU


/* ---- Inline helpers (explicit loops to prevent clang freestanding memcpy/memset libcalls) ---- */
static inline void mem_zero(volatile void *dst, ULONG n) {
    volatile UCHAR *d = (volatile UCHAR *)dst;
    for (ULONG i = 0U; i < n; ++i) d[i] = 0U;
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

static inline ULONG mmio_rd(const volatile ULONG *base, ULONG off) {
    return base[off >> 2];
}

static inline void mmio_wr(volatile ULONG *base, ULONG off, ULONG val) {
    base[off >> 2] = val;
    __asm__ volatile("dsb sy" ::: "memory");
}

/* ---- Diagnostic breadcrumbs: HKLM\SYSTEM\CurrentControlSet\Services\op3batt\Parameters ---- */
static HANDLE reg_open_params(void) {
    UNICODE_STRING kpath;
    OBJECT_ATTRIBUTES oa;
    HANDLE hk = 0;
    RtlInitUnicodeString(&kpath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\op3batt\\Parameters");
    mem_zero(&oa, sizeof(oa));
    oa.Length = sizeof(oa);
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
    ZwSetValueKey(hk, &vname, 0U, 4U /* REG_DWORD */, &val, sizeof(val));
}

static void reg_log_single_dword(const WCHAR *name, ULONG val) {
    HANDLE hk = reg_open_params();
    if (!hk) return;
    reg_set_dword(hk, name, val);
    ZwFlushKey(hk);
    ZwClose(hk);
}

/* ---- Device Extension ---- */
typedef struct {
    DEVICE_OBJECT  *fdo;
    DEVICE_OBJECT  *pdo;
    DEVICE_OBJECT  *lower_dev;
    PVOID           class_data;

    KSPIN_LOCK      lock;
    OP3B_STATE      state;

    volatile ULONG *gcc;
    volatile ULONG *tlmm27_28;
    volatile ULONG *qup6;

    volatile ULONG *obs_chgr;    /* PPID 0x0210 (RO Observer only) */
    volatile ULONG *obs_bat_if;  /* PPID 0x0212 (RO Observer only) */
    volatile ULONG *obs_misc;    /* PPID 0x0216 (RO Observer only) */
    volatile ULONG *obs_fg;      /* PPID 0x0240 (RO Observer only) */

    /* Tier 2 PMI8994 RGB LED SPMI channels (strictly PPID 0x03B1/0x03B2/0x03B3/0x03D0) */
    volatile ULONG *obs_lpg[3];  /* 0=Blue(0x03B1), 1=Green(0x03B2), 2=Red(0x03B3) */
    volatile ULONG *chnl_lpg[3];
    volatile ULONG *obs_rgb;     /* PPID 0x03D0 RGB_LED */
    volatile ULONG *chnl_rgb;

    USHORT          apid_chgr;
    USHORT          apid_bat_if;
    USHORT          apid_misc;
    USHORT          apid_fg;
    USHORT          apid_lpg[3];
    USHORT          apid_rgb;

    UCHAR           qup_inited;
    UCHAR           hw_started;
    UCHAR           dc_cached_ok;
    UCHAR           logged_first;
    USHORT          dc_cached_mah;
    UCHAR           spmi_led_ready;
    UCHAR           led_mode;    /* OP3B_LED_MODE_NONE / HWN0 / SPMI */

    ULONG           led_rgb_type; /* (rgb_type<<24)|(rgb_sub<<16)|(lpg_type<<8)|lpg_sub */
    ULONG           gpio27_before;
    ULONG           gpio28_before;
    ULONG           clk_blsp1_before;
    ULONG           clk_heals;
    ULONG           pin_heals;
    ULONG           bq_ok_count;
    ULONG           bq_err_count;
    ULONG           notify_count;
    ULONG           log_updates;

    OP3B_RAW_SAMPLE last_raw;
    ULONG           last_logged_ps;
    UCHAR           last_logged_soc;
    UCHAR           last_logged_src;
    UCHAR           led_applied_state; /* OP3B_LED_STATE or OP3B_LED_STATE_UNSET (0xFF) */
    UCHAR           led_logged_once;

    NTSTATUS        led_last_rc;
    NTSTATUS        led_hwn_rc;
    ULONG           led_hwn_step;
    ULONG           led_spmi_rc;
    ULONG           led_updates;

    KEVENT          stop_event;
    KEVENT          disp_event;
    PVOID           disp_cb_handle;
    NTSTATUS        disp_cb_rc;
    volatile ULONG  display_on;
    ULONG           disp_cb_count;
    PVOID           thread_obj;
    volatile ULONG  stop_flag;
} OP3B_DEV_EXT;

/* ---- MSM8996 BLSP1 QUP6 Clock & TLMM GPIO 27/28 Helpers ---- */
static void op3b_ensure_gcc_branch(volatile ULONG *gcc, ULONG cbcr_off, ULONG rcgr_off) {
    ULONG v = mmio_rd(gcc, cbcr_off);
    if ((v & 1U) == 0U || (v & 0x80000000U) != 0U) {
        if (rcgr_off) {
            if ((mmio_rd(gcc, rcgr_off) & 0x80000000U) != 0U) {
                mmio_wr(gcc, rcgr_off + 4U, 0U);
                mmio_wr(gcc, rcgr_off, mmio_rd(gcc, rcgr_off) | 1U);
                for (ULONG i = 0U; i < 2000U && (mmio_rd(gcc, rcgr_off) & 1U); ++i) {
                    KeStallExecutionProcessor(1U);
                }
            }
        }
        mmio_wr(gcc, cbcr_off, v | 1U);
        for (ULONG i = 0U; i < 2000U && (mmio_rd(gcc, cbcr_off) & 0x80000000U); ++i) {
            KeStallExecutionProcessor(1U);
        }
    }
}

static BOOLEAN op3b_ensure_qup6_clocks(OP3B_DEV_EXT *d) {
    volatile ULONG *gcc = d->gcc;
    if (!gcc) return 0U;

    BOOLEAN healed = 0U;
    ULONG vote = mmio_rd(gcc, OP3B_GCC_BRANCH_ENA_VOTE);
    if ((vote & (1U << 17)) == 0U) {
        mmio_wr(gcc, OP3B_GCC_BRANCH_ENA_VOTE, vote | (1U << 17));
        healed = 1U;
    }
    if ((mmio_rd(gcc, OP3B_GCC_BLSP1_AHB_CBCR) & 0x80000000U) != 0U) {
        for (ULONG i = 0U; i < 2000U && (mmio_rd(gcc, OP3B_GCC_BLSP1_AHB_CBCR) & 0x80000000U); ++i) {
            KeStallExecutionProcessor(1U);
        }
    }
    if ((mmio_rd(gcc, OP3B_GCC_BLSP1_QUP6_I2C_CBCR) & 0x80000001U) != 1U) {
        op3b_ensure_gcc_branch(gcc, OP3B_GCC_BLSP1_QUP6_I2C_CBCR, OP3B_GCC_BLSP1_QUP6_I2C_RCGR);
        healed = 1U;
    }
    if (healed) d->clk_heals++;

    /* Strictly require BOTH BLSP1 AHB and QUP6 I2C branches ON before touching QUP6 MMIO */
    if ((mmio_rd(gcc, OP3B_GCC_BLSP1_AHB_CBCR) & 0x80000000U) != 0U) return 0U;
    if ((mmio_rd(gcc, OP3B_GCC_BLSP1_QUP6_I2C_CBCR) & 0x80000000U) != 0U) return 0U;
    return 1U;
}

static void op3b_ensure_i2c6_pins(OP3B_DEV_EXT *d, BOOLEAN record_before) {
    volatile ULONG *t = d->tlmm27_28;
    if (!t) return;
    ULONG c27 = mmio_rd(t, 0x0000U);
    ULONG c28 = mmio_rd(t, 0x1000U);
    if (record_before) {
        d->gpio27_before = c27;
        d->gpio28_before = c28;
    }
    BOOLEAN healed = 0U;
    if ((c27 & OP3B_TLMM_FUNC_MASK) != (OP3B_TLMM_I2C6_CFG & OP3B_TLMM_FUNC_MASK)) {
        mmio_wr(t, 0x0000U, OP3B_TLMM_I2C6_CFG);
        healed = 1U;
    }
    if ((c28 & OP3B_TLMM_FUNC_MASK) != (OP3B_TLMM_I2C6_CFG & OP3B_TLMM_FUNC_MASK)) {
        mmio_wr(t, 0x1000U, OP3B_TLMM_I2C6_CFG);
        healed = 1U;
    }
    if (healed && !record_before) {
        d->pin_heals++;
    }
}

/* ---- BLSP1 QUP6 100 kHz I2C Master (proven MSM8996 sequence from op3touch.c) ---- */
static int qup_wait_bits(volatile ULONG *qup, ULONG off, ULONG mask, ULONG want, ULONG loops) {
    for (ULONG i = 0U; i < loops; ++i) {
        if ((mmio_rd(qup, off) & mask) == want) return 0;
        KeStallExecutionProcessor(10U);
    }
    return -1;
}

static int qup_state(volatile ULONG *qup, ULONG s) {
    if (qup_wait_bits(qup, QUP_STATE, QUP_STATE_VALID, QUP_STATE_VALID, 1000U) != 0) return -1;
    mmio_wr(qup, QUP_STATE, s);
    return qup_wait_bits(qup, QUP_STATE, QUP_STATE_VALID | 3U, QUP_STATE_VALID | s, 1000U);
}

static int qup_init_100khz(volatile ULONG *qup) {
    mmio_wr(qup, QUP_SW_RESET, 1U);
    if (qup_wait_bits(qup, QUP_STATE, QUP_STATE_VALID, QUP_STATE_VALID, 1000U) != 0) return -1;
    mmio_wr(qup, QUP_CONFIG, (2U << 8) | 15U);
    mmio_wr(qup, QUP_IO_MODE, QUP_REPACK_EN);
    mmio_wr(qup, QUP_OPERATIONAL_MASK, 0U);
    mmio_wr(qup, QUP_ERROR_FLAGS_EN, 0U);
    mmio_wr(qup, QUP_I2C_MASTER_GEN, 0U);
    mmio_wr(qup, QUP_I2C_CLK_CTL, QUP_I2C_CLK_100KHZ);
    return 0;
}

/* Issue a 1-byte register command pointer to TI BQ27541 (0x55) — strictly read pointer only. */
static int bq_select_reg(volatile ULONG *qup, UCHAR reg) {
    if (qup_state(qup, 0U) != 0) return -1;
    mmio_wr(qup, QUP_IO_MODE, QUP_REPACK_EN);
    mmio_wr(qup, QUP_MX_WRITE_CNT, 2U);
    if (qup_state(qup, QUP_RUN) != 0 || qup_state(qup, QUP_PAUSE) != 0) return -1;
    ULONG w0 = TAG_START | ((ULONG)OP3B_BQ_I2C_ADDR << 1);
    ULONG w1 = TAG_STOP | (ULONG)reg;
    mmio_wr(qup, QUP_OUT_FIFO, w0 | (w1 << 16));
    if (qup_state(qup, QUP_RUN) != 0) return -1;
    if (qup_wait_bits(qup, QUP_OPERATIONAL, OUT_NOT_EMPTY, 0U, 3000U) != 0) return -1;
    KeStallExecutionProcessor(250U);
    if (mmio_rd(qup, QUP_I2C_STATUS) & I2C_STATUS_ERRMASK) return -2;
    return 0;
}

static int bq_read_word(volatile ULONG *qup, UCHAR reg, USHORT *out_val) {
    if (bq_select_reg(qup, reg) != 0) return -1;
    if (qup_state(qup, 0U) != 0) return -2;
    mmio_wr(qup, QUP_IO_MODE, QUP_REPACK_EN);
    mmio_wr(qup, QUP_MX_READ_CNT, 2U);
    if (qup_state(qup, QUP_RUN) != 0 || qup_state(qup, QUP_PAUSE) != 0) return -2;
    mmio_wr(qup, QUP_OUT_FIFO, ((TAG_REC | 2U) << 16) | TAG_START | ((ULONG)OP3B_BQ_I2C_ADDR << 1) | 1U);
    if (qup_state(qup, QUP_RUN) != 0) return -2;

    int ok = 0;
    for (ULONG t = 0U; t < 3000U; ++t) {
        if (mmio_rd(qup, QUP_OPERATIONAL) & IN_NOT_EMPTY) { ok = 1; break; }
        if (mmio_rd(qup, QUP_I2C_STATUS) & I2C_STATUS_ERRMASK) return -3;
        KeStallExecutionProcessor(10U);
    }
    if (!ok) return -4;

    ULONG v = mmio_rd(qup, QUP_IN_FIFO);
    UCHAR lo = (UCHAR)(v & 0xFFU);
    UCHAR hi = (UCHAR)((v >> 16) & 0xFFU);
    *out_val = (USHORT)((ULONG)lo | ((ULONG)hi << 8));
    /* Respect BQ27541 t_BUF (>= 66 us bus-free time between consecutive standard commands). */
    KeStallExecutionProcessor(150U);
    return 0;
}

/* ---- MSM8996 SPMI PMIC Arbiter v2 Observer & LED-Only CHNLS Helpers ---- */
static int spmi_obs_readb_st(volatile ULONG *obs, UCHAR reg, UCHAR *out, ULONG *out_st) {
    if (out_st) *out_st = 0U;
    if (!obs) return -1;
    ULONG cmd = (OP3B_SPMI_OP_EXT_READL << 27) | (((ULONG)reg & 0xFFU) << 4) | 0U;
    mmio_wr(obs, OP3B_SPMI_CH_CMD, cmd);
    for (ULONG i = 0U; i < OP3B_SPMI_POLL_MAX_US; ++i) {
        KeStallExecutionProcessor(1U);
        ULONG st = mmio_rd(obs, OP3B_SPMI_CH_STATUS);
        if (st == 0U) continue;
        if (out_st) *out_st = st;
        if ((st & OP3B_SPMI_STATUS_ERR_MASK) != 0U || (st & OP3B_SPMI_STATUS_DONE) == 0U) {
            return -2;
        }
        *out = (UCHAR)(mmio_rd(obs, OP3B_SPMI_CH_RDATA0) & 0xFFU);
        return 0;
    }
    if (out_st) *out_st = 0xFFU; /* timeout */
    return -3;
}

static int spmi_obs_readb(volatile ULONG *obs, UCHAR reg, UCHAR *out) {
    return spmi_obs_readb_st(obs, reg, out, 0);
}

/* Matches battle-tested op3_btn_backlight.inc.c (Run 112-129): 1 us initial stall,
 * EXT_WRITEL=0, safe STATUS.DENIED check without crash or hang. */
static int spmi_chnl_writeb(volatile ULONG *chnl, UCHAR reg, UCHAR val, ULONG *out_st) {
    if (out_st) *out_st = 0U;
    if (!chnl) return -1;
    mmio_wr(chnl, OP3B_SPMI_CH_WDATA0, (ULONG)val & 0xFFU);
    ULONG cmd = (OP3B_SPMI_OP_EXT_WRITEL << 27) | (((ULONG)reg & 0xFFU) << 4) | 0U;
    mmio_wr(chnl, OP3B_SPMI_CH_CMD, cmd);
    for (ULONG i = 0U; i < OP3B_SPMI_POLL_MAX_US; ++i) {
        KeStallExecutionProcessor(1U);
        ULONG st = mmio_rd(chnl, OP3B_SPMI_CH_STATUS);
        if (st == 0U) continue;
        if (out_st) *out_st = st;
        if ((st & OP3B_SPMI_STATUS_ERR_MASK) != 0U || (st & OP3B_SPMI_STATUS_DONE) == 0U) {
            return -2;
        }
        return 0;
    }
    if (out_st) *out_st = 0xFFU; /* timeout */
    return -3;
}

static int spmi_chnl_masked_writeb(
    volatile ULONG *obs,
    volatile ULONG *chnl,
    UCHAR reg,
    UCHAR mask,
    UCHAR val,
    ULONG *out_st)
{
    if (mask == 0xFFU) {
        return spmi_chnl_writeb(chnl, reg, val, out_st);
    }
    UCHAR cur = 0U;
    int rc = spmi_obs_readb_st(obs, reg, &cur, out_st);
    if (rc != 0) return rc;
    UCHAR next = (UCHAR)((cur & (UCHAR)~mask) | (val & mask));
    return spmi_chnl_writeb(chnl, reg, next, out_st);
}

static volatile ULONG *spmi_map_obs_apid_ex(USHORT apid, UCHAR *out_type, UCHAR *out_sub) {
    if (out_type) *out_type = 0U;
    if (out_sub)  *out_sub  = 0U;
    if (apid == OP3B_APID_INVALID || apid >= OP3B_SPMI_MAX_APIDS) return 0;
    ULONGLONG phys = OP3B_SPMI_OBSRVR_PHYS + (ULONGLONG)apid * OP3B_SPMI_APID_STRIDE;
    volatile ULONG *obs = (volatile ULONG *)MmMapIoSpaceEx(phys, OP3B_SPMI_CH_MAP_SIZE, PAGE_READWRITE_NOCACHE);
    if (!obs) return 0;
    UCHAR ptype = 0U, psub = 0U;
    if (spmi_obs_readb(obs, OP3B_SPMI_REG_PERPH_TYPE, &ptype) != 0 || ptype == 0x00U || ptype == 0xFFU) {
        MmUnmapIoSpace((PVOID)obs, OP3B_SPMI_CH_MAP_SIZE);
        return 0;
    }
    (void)spmi_obs_readb(obs, OP3B_SPMI_REG_PERPH_SUBTYPE, &psub);
    if (out_type) *out_type = ptype;
    if (out_sub)  *out_sub  = psub;
    return obs;
}

static volatile ULONG *spmi_map_obs_apid(USHORT apid) {
    return spmi_map_obs_apid_ex(apid, 0, 0);
}

static volatile ULONG *spmi_map_chnl_led_apid(USHORT apid) {
    if (apid == OP3B_APID_INVALID || apid >= OP3B_SPMI_MAX_APIDS) return 0;
    ULONGLONG phys = OP3B_SPMI_CHNLS_PHYS + (ULONGLONG)apid * OP3B_SPMI_APID_STRIDE;
    return (volatile ULONG *)MmMapIoSpaceEx(phys, OP3B_SPMI_CH_MAP_SIZE, PAGE_READWRITE_NOCACHE);
}

static void op3b_unmap_spmi_led(OP3B_DEV_EXT *d) {
    for (ULONG i = 0U; i < 3U; ++i) {
        if (d->chnl_lpg[i]) { MmUnmapIoSpace((PVOID)d->chnl_lpg[i], OP3B_SPMI_CH_MAP_SIZE); d->chnl_lpg[i] = 0; }
        if (d->obs_lpg[i])  { MmUnmapIoSpace((PVOID)d->obs_lpg[i],  OP3B_SPMI_CH_MAP_SIZE); d->obs_lpg[i]  = 0; }
    }
    if (d->chnl_rgb) { MmUnmapIoSpace((PVOID)d->chnl_rgb, OP3B_SPMI_CH_MAP_SIZE); d->chnl_rgb = 0; }
    if (d->obs_rgb)  { MmUnmapIoSpace((PVOID)d->obs_rgb,  OP3B_SPMI_CH_MAP_SIZE); d->obs_rgb  = 0; }
    d->spmi_led_ready = 0U;
}

static void op3b_discover_spmi(OP3B_DEV_EXT *d) {
    d->apid_chgr   = OP3B_APID_INVALID;
    d->apid_bat_if = OP3B_APID_INVALID;
    d->apid_misc   = OP3B_APID_INVALID;
    d->apid_fg     = OP3B_APID_INVALID;
    d->apid_lpg[0] = OP3B_APID_INVALID;
    d->apid_lpg[1] = OP3B_APID_INVALID;
    d->apid_lpg[2] = OP3B_APID_INVALID;
    d->apid_rgb    = OP3B_APID_INVALID;
    d->spmi_led_ready = 0U;
    d->led_rgb_type   = 0U;

    const volatile ULONG *core = (const volatile ULONG *)MmMapIoSpaceEx(
        OP3B_SPMI_CORE_PHYS, OP3B_SPMI_CORE_SIZE, PAGE_READONLY_NOCACHE);
    if (!core) return;

    ULONG ver = mmio_rd(core, 0x000U);
    if (ver >= OP3B_SPMI_VERSION_V2_MIN) {
        for (USHORT apid = 0U; apid < OP3B_SPMI_MAX_APIDS; ++apid) {
            ULONG ppid = (mmio_rd(core, OP3B_SPMI_REG_CHNL(apid)) >> 8) & 0xFFFU;
            if (ppid == OP3B_PPID_SMBCHG_CHGR) {
                d->apid_chgr = apid;
            } else if (ppid == OP3B_PPID_SMBCHG_BAT_IF) {
                d->apid_bat_if = apid;
            } else if (ppid == OP3B_PPID_SMBCHG_MISC) {
                d->apid_misc = apid;
            } else if (ppid == OP3B_PPID_FG_SOC) {
                d->apid_fg = apid;
            } else if (ppid == OP3B_PPID_LPG_BLUE) {
                d->apid_lpg[OP3B_SPMI_DEV_LPG_BLUE] = apid;
            } else if (ppid == OP3B_PPID_LPG_GREEN) {
                d->apid_lpg[OP3B_SPMI_DEV_LPG_GREEN] = apid;
            } else if (ppid == OP3B_PPID_LPG_RED) {
                d->apid_lpg[OP3B_SPMI_DEV_LPG_RED] = apid;
            } else if (ppid == OP3B_PPID_RGB_LED) {
                d->apid_rgb = apid;
            }
        }
    }
    MmUnmapIoSpace((PVOID)core, OP3B_SPMI_CORE_SIZE);

    /* Battery / charger / FG peripherals: strictly READ-ONLY Observer mappings */
    d->obs_chgr   = spmi_map_obs_apid(d->apid_chgr);
    d->obs_bat_if = spmi_map_obs_apid(d->apid_bat_if);
    d->obs_misc   = spmi_map_obs_apid(d->apid_misc);
    d->obs_fg     = spmi_map_obs_apid(d->apid_fg);

    /* Tier 2 PMI8994 RGB LED peripherals: verify all 4 distinct PPIDs & PERPH_TYPE
     * via read-only Observer BEFORE mapping any CHNLS write page. */
    if (d->apid_lpg[0] < OP3B_SPMI_MAX_APIDS &&
        d->apid_lpg[1] < OP3B_SPMI_MAX_APIDS &&
        d->apid_lpg[2] < OP3B_SPMI_MAX_APIDS &&
        d->apid_rgb    < OP3B_SPMI_MAX_APIDS &&
        d->apid_lpg[0] != d->apid_lpg[1] &&
        d->apid_lpg[0] != d->apid_lpg[2] &&
        d->apid_lpg[1] != d->apid_lpg[2] &&
        d->apid_rgb    != d->apid_lpg[0] &&
        d->apid_rgb    != d->apid_lpg[1] &&
        d->apid_rgb    != d->apid_lpg[2])
    {
        UCHAR lt[3] = { 0U, 0U, 0U };
        UCHAR ls[3] = { 0U, 0U, 0U };
        UCHAR rt = 0U, rs = 0U;
        d->obs_lpg[0] = spmi_map_obs_apid_ex(d->apid_lpg[0], &lt[0], &ls[0]);
        d->obs_lpg[1] = spmi_map_obs_apid_ex(d->apid_lpg[1], &lt[1], &ls[1]);
        d->obs_lpg[2] = spmi_map_obs_apid_ex(d->apid_lpg[2], &lt[2], &ls[2]);
        d->obs_rgb    = spmi_map_obs_apid_ex(d->apid_rgb,    &rt,    &rs);
        d->led_rgb_type = ((ULONG)rt << 24) | ((ULONG)rs << 16) | ((ULONG)lt[0] << 8) | (ULONG)ls[0];

        if (d->obs_lpg[0] && d->obs_lpg[1] && d->obs_lpg[2] && d->obs_rgb &&
            op3b_spmi_led_types_valid(lt[0], lt[1], lt[2], rt))
        {
            d->chnl_lpg[0] = spmi_map_chnl_led_apid(d->apid_lpg[0]);
            d->chnl_lpg[1] = spmi_map_chnl_led_apid(d->apid_lpg[1]);
            d->chnl_lpg[2] = spmi_map_chnl_led_apid(d->apid_lpg[2]);
            d->chnl_rgb    = spmi_map_chnl_led_apid(d->apid_rgb);
            if (d->chnl_lpg[0] && d->chnl_lpg[1] && d->chnl_lpg[2] && d->chnl_rgb) {
                d->spmi_led_ready = 1U;
            } else {
                op3b_unmap_spmi_led(d);
            }
        } else {
            op3b_unmap_spmi_led(d);
        }
    }
}

/* ---- Read one full hardware telemetry snapshot (100% read-only) ---- */
static void op3b_read_hardware(OP3B_DEV_EXT *d, OP3B_RAW_SAMPLE *raw) {
    mem_zero(raw, sizeof(*raw));

    /* 1. TI BQ27541 on BLSP1 QUP6 @ 0x55 */
    if (d->qup6 && op3b_ensure_qup6_clocks(d)) {
        op3b_ensure_i2c6_pins(d, 0U);
        if (!d->qup_inited) {
            if (qup_init_100khz(d->qup6) == 0) {
                d->qup_inited = 1U;
            }
        }
        if (d->qup_inited) {
            USHORT volt = 0U, soc = 0U, fcc = 0U, rm = 0U, ai = 0U, temp = 0U, flags = 0U, cc = 0U;
            int rc = bq_read_word(d->qup6, OP3B_BQ_REG_VOLT, &volt);
            if (rc != 0) {
                /* Re-init QUP6 once and retry to recover from bus idle/clock stretch */
                if (qup_init_100khz(d->qup6) == 0) {
                    KeStallExecutionProcessor(500U);
                    rc = bq_read_word(d->qup6, OP3B_BQ_REG_VOLT, &volt);
                }
            }
            if (rc == 0 && bq_read_word(d->qup6, OP3B_BQ_REG_SOC, &soc) == 0) {
                raw->bq_valid   = 1U;
                raw->bq_volt_mv = volt;
                raw->bq_soc     = soc;
                if (bq_read_word(d->qup6, OP3B_BQ_REG_FCC, &fcc) == 0) raw->bq_fcc_mah = fcc;
                if (bq_read_word(d->qup6, OP3B_BQ_REG_RM, &rm) == 0) raw->bq_rm_mah = rm;
                if (bq_read_word(d->qup6, OP3B_BQ_REG_AI, &ai) == 0) {
                    raw->bq_curr_ma = (int16_t)ai;
                } else {
                    raw->bq_curr_ma = (int16_t)0x7FFF; /* mark out-of-range -> UNKNOWN_RATE */
                }
                if (bq_read_word(d->qup6, OP3B_BQ_REG_TEMP, &temp) == 0) raw->bq_temp_01k = temp;
                if (bq_read_word(d->qup6, OP3B_BQ_REG_FLAGS, &flags) == 0) raw->bq_flags = flags;
                if (bq_read_word(d->qup6, OP3B_BQ_REG_CC, &cc) == 0) raw->bq_cycles = cc;
                if (!d->dc_cached_ok) {
                    USHORT dc = 0U;
                    if (bq_read_word(d->qup6, OP3B_BQ_REG_DC, &dc) == 0 &&
                        dc >= OP3B_MIN_VALID_MAH && dc <= OP3B_MAX_VALID_MAH) {
                        d->dc_cached_mah = dc;
                        d->dc_cached_ok  = 1U;
                    }
                }
                raw->bq_dc_mah = d->dc_cached_ok ? d->dc_cached_mah : 0U;
                d->bq_ok_count++;
            } else {
                d->bq_err_count++;
            }
        }
    }

    /* 2. PMI8994 SMBCHG_CHGR (PPID 0x0210) */
    if (d->obs_chgr) {
        UCHAR rt = 0U, cs = 0U;
        if (spmi_obs_readb(d->obs_chgr, OP3B_REG_INT_RT_STS, &rt) == 0 &&
            spmi_obs_readb(d->obs_chgr, OP3B_REG_CHGR_STS, &cs) == 0) {
            raw->chgr_valid  = 1U;
            raw->chgr_rt_sts = rt;
            raw->chgr_sts    = cs;
        }
    }

    /* 3. PMI8994 SMBCHG_BAT_IF (PPID 0x0212) */
    if (d->obs_bat_if) {
        UCHAR bp = 0U;
        if (spmi_obs_readb(d->obs_bat_if, OP3B_REG_BAT_PRES_STATUS, &bp) == 0) {
            raw->bat_if_valid = 1U;
            raw->bat_pres_sts = bp;
        }
    }

    /* 4. PMI8994 SMBCHG_MISC (PPID 0x0216) */
    if (d->obs_misc) {
        UCHAR rt = 0U, idev = 0U;
        if (spmi_obs_readb(d->obs_misc, OP3B_REG_INT_RT_STS, &rt) == 0 &&
            spmi_obs_readb(d->obs_misc, OP3B_REG_MISC_IDEV_STS, &idev) == 0) {
            raw->misc_valid    = 1U;
            raw->misc_rt_sts   = rt;
            raw->misc_idev_sts = idev;
        }
    }

    /* 5. PMI8994 FG_SOC (PPID 0x0240) — fallback & diagnostic cross-check */
    if (d->obs_fg) {
        UCHAR fg_raw = 0U;
        if (spmi_obs_readb(d->obs_fg, OP3B_REG_FG_MONOTONIC_SOC, &fg_raw) == 0) {
            raw->fg_valid   = 1U;
            raw->fg_soc_raw = fg_raw;
        }
    }
}

static void op3b_log_telemetry(OP3B_DEV_EXT *d, const OP3B_RAW_SAMPLE *raw, const OP3B_STATE *snap) {
    HANDLE hk = reg_open_params();
    if (!hk) return;
    reg_set_dword(hk, L"Source",      (ULONG)snap->source);
    reg_set_dword(hk, L"Soc",         (ULONG)snap->soc_pct);
    reg_set_dword(hk, L"VoltMv",      snap->volt_mv);
    reg_set_dword(hk, L"CurrMa",      (ULONG)(LONG)raw->bq_curr_ma);
    reg_set_dword(hk, L"Temp01K",     snap->temp_valid ? snap->temp_01k : 0U);
    reg_set_dword(hk, L"RemMah",      (ULONG)raw->bq_rm_mah);
    reg_set_dword(hk, L"FccMah",      (ULONG)raw->bq_fcc_mah);
    reg_set_dword(hk, L"DcMah",       (ULONG)raw->bq_dc_mah);
    reg_set_dword(hk, L"BqFlags",     (ULONG)raw->bq_flags);
    reg_set_dword(hk, L"Cycles",      snap->cycle_count);
    reg_set_dword(hk, L"PowerState",  snap->power_state);
    reg_set_dword(hk, L"CapMwh",      snap->rem_cap_mwh);
    reg_set_dword(hk, L"FullMwh",     snap->full_cap_mwh);
    reg_set_dword(hk, L"RateMw",      (ULONG)snap->rate_mw);
    reg_set_dword(hk, L"PmiChgrRt",   (ULONG)raw->chgr_rt_sts);
    reg_set_dword(hk, L"PmiChgrSts",  (ULONG)raw->chgr_sts);
    reg_set_dword(hk, L"PmiBatPres",  (ULONG)raw->bat_pres_sts);
    reg_set_dword(hk, L"PmiMiscRt",   (ULONG)raw->misc_rt_sts);
    reg_set_dword(hk, L"PmiMiscIdev", (ULONG)raw->misc_idev_sts);
    reg_set_dword(hk, L"PmiFgRaw",    (ULONG)raw->fg_soc_raw);
    reg_set_dword(hk, L"BqOkCount",   d->bq_ok_count);
    reg_set_dword(hk, L"BqErrCount",  d->bq_err_count);
    reg_set_dword(hk, L"PinHeals",    d->pin_heals);
    reg_set_dword(hk, L"ClkHeals",    d->clk_heals);
    reg_set_dword(hk, L"NotifyCount", d->notify_count);
    reg_set_dword(hk, L"LedState",    (ULONG)d->led_applied_state);
    reg_set_dword(hk, L"LedMode",     (ULONG)d->led_mode);
    reg_set_dword(hk, L"LedRc",       (ULONG)d->led_last_rc);
    reg_set_dword(hk, L"LedHwnRc",    (ULONG)d->led_hwn_rc);
    reg_set_dword(hk, L"LedHwnStep",  d->led_hwn_step);
    reg_set_dword(hk, L"LedSpmiRc",   d->led_spmi_rc);
    reg_set_dword(hk, L"LedUpdates",  d->led_updates);
    reg_set_dword(hk, L"DispCbRc",    (ULONG)d->disp_cb_rc);
    reg_set_dword(hk, L"DispOn",      d->display_on);
    reg_set_dword(hk, L"DispCbCount", d->disp_cb_count);
    ZwFlushKey(hk);
    ZwClose(hk);
}

/* ---- Two-Tier Physical RGB Charging LED (Tier 1: HWN0 IOCTL, Tier 2: Direct PMI8994 SPMI) ----
 * Runs strictly at PASSIVE_LEVEL from op3b_poll_thread / op3b_stop_hw ONLY on state
 * transitions (never in PnP START_DEVICE, never inside spinlocks, zero persistent
 * FILE_OBJECT handle held on HWN0).
 *  - Tier 1 matches qcbattmngr8996!0x41b874..0x41ba74 (IOCTL_HWN_SET_STATE 0x00228000,
 *    HwNCycleCount=0x3B9ACA00, FileObject=NULL so mshwnclx!0x10004d50 keeps LED lit).
 *  - Tier 2 fires ONLY if Tier 1 fails, writing the Unicorn-verified qcpmic8996/qchwnled8996
 *    register sequence directly to PMI8994 PPIDs 0x03B1..0x03B3 (LPG) & 0x03D0 (RGB_LED).
 */
static NTSTATUS op3b_hwn_send_1led(
    DEVICE_OBJECT *dev_obj,
    ULONG led_id,
    BOOLEAN on,
    ULONG intensity)
{
    OP3B_HWN_PACKET_1LED pkt;
    op3b_hwn_build_1led(&pkt, led_id, on, intensity);

    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    KeInitializeEvent(&ev, 0U /* NotificationEvent */, 0U);
    iosb.Status = STATUS_SUCCESS;
    iosb.Information = 0U;

    IRP *irp = IoBuildDeviceIoControlRequest(
        OP3B_IOCTL_HWN_SET_STATE,
        dev_obj,
        &pkt,
        (ULONG)sizeof(pkt),
        0,
        0U,
        0U /* InternalDeviceIoControl = FALSE */,
        &ev,
        &iosb);
    if (!irp) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    NTSTATUS st = IofCallDriver(dev_obj, irp);
    if (st == STATUS_PENDING) {
        (void)KeWaitForSingleObject(&ev, 0U, 0U, 0U, 0);
        st = iosb.Status;
    }
    return st;
}

static NTSTATUS op3b_hwn_apply_led(OP3B_LED_STATE target, ULONG *out_step) {
    if (out_step) *out_step = 1U;
    WCHAR *sym_list = 0;
    NTSTATUS st = IoGetDeviceInterfaces(&k_guid_hwn_led, 0, 0U /* active only */, &sym_list);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    if (!sym_list) {
        return STATUS_NO_SUCH_DEVICE;
    }
    if (sym_list[0] == 0U) {
        ExFreePool(sym_list);
        return STATUS_NO_SUCH_DEVICE;
    }

    if (out_step) *out_step = 2U;
    UNICODE_STRING us;
    RtlInitUnicodeString(&us, sym_list);
    PVOID file_obj = 0;
    DEVICE_OBJECT *dev_obj = 0;
    st = IoGetDeviceObjectPointer(&us, 0x10000000U /* GENERIC_ALL */, &file_obj, &dev_obj);
    ExFreePool(sym_list);
    if (!NT_SUCCESS(st) || !file_obj || !dev_obj) {
        if (file_obj) ObfDereferenceObject(file_obj);
        return NT_SUCCESS(st) ? STATUS_NO_SUCH_DEVICE : st;
    }

    /* Turn OFF inactive channels first to avoid momentary dual-color flash on transitions. */
    NTSTATUS rc = STATUS_SUCCESS;
    ULONG step = 6U;
    if (target == Op3LedOff) {
        NTSTATUS r0 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_BLUE,  0U, 0U);
        NTSTATUS r1 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_GREEN, 0U, 0U);
        NTSTATUS r2 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_RED,   0U, 0U);
        if (!NT_SUCCESS(r0))      { rc = r0; step = 3U; }
        else if (!NT_SUCCESS(r1)) { rc = r1; step = 4U; }
        else if (!NT_SUCCESS(r2)) { rc = r2; step = 5U; }
    } else if (target == Op3LedCharging) {
        NTSTATUS r0 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_BLUE,  0U, 0U);
        NTSTATUS r1 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_GREEN, 0U, 0U);
        NTSTATUS r2 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_RED,   1U, OP3B_LED_INTENSITY_ON);
        if (!NT_SUCCESS(r2))      { rc = r2; step = 5U; }
        else if (!NT_SUCCESS(r0)) { rc = r0; step = 3U; }
        else if (!NT_SUCCESS(r1)) { rc = r1; step = 4U; }
    } else { /* Op3LedFull */
        NTSTATUS r0 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_BLUE,  0U, 0U);
        NTSTATUS r1 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_RED,   0U, 0U);
        NTSTATUS r2 = op3b_hwn_send_1led(dev_obj, OP3B_HWN_LED_GREEN, 1U, OP3B_LED_INTENSITY_ON);
        if (!NT_SUCCESS(r2))      { rc = r2; step = 5U; }
        else if (!NT_SUCCESS(r0)) { rc = r0; step = 3U; }
        else if (!NT_SUCCESS(r1)) { rc = r1; step = 4U; }
    }

    if (out_step) *out_step = step;
    ObfDereferenceObject(file_obj);
    return rc;
}

static NTSTATUS op3b_spmi_apply_led(OP3B_DEV_EXT *d, OP3B_LED_STATE target) {
    if (!d->spmi_led_ready) {
        d->led_spmi_rc = 0xE000FF00U;
        return STATUS_NO_SUCH_DEVICE;
    }

    OP3B_SPMI_LED_OP ops[OP3B_SPMI_LED_MAX_OPS];
    ULONG n = op3b_spmi_build_led_ops(target, OP3B_LED_INTENSITY_ON, ops, OP3B_SPMI_LED_MAX_OPS);
    for (ULONG i = 0U; i < n; ++i) {
        volatile ULONG *obs = 0;
        volatile ULONG *chnl = 0;
        UCHAR dev = ops[i].dev;
        if (dev <= OP3B_SPMI_DEV_LPG_RED) {
            obs  = d->obs_lpg[dev];
            chnl = d->chnl_lpg[dev];
        } else if (dev == OP3B_SPMI_DEV_RGB_LED) {
            obs  = d->obs_rgb;
            chnl = d->chnl_rgb;
        }
        ULONG spmi_st = 0U;
        int rc = spmi_chnl_masked_writeb(obs, chnl, ops[i].reg, ops[i].mask, ops[i].val, &spmi_st);
        if (rc != 0) {
            d->led_spmi_rc = 0xE0000000U | ((i & 0xFFU) << 8) | (spmi_st & 0xFFU);
            return STATUS_IO_DEVICE_ERROR;
        }
    }

    d->led_spmi_rc = 0U;
    return STATUS_SUCCESS;
}

static void op3b_hwn_sync_led(OP3B_DEV_EXT *d, const OP3B_STATE *snap) {
    OP3B_LED_STATE desired = op3b_desired_led_state(snap);
    if ((UCHAR)desired == d->led_applied_state) {
        return;
    }

    NTSTATUS prev_rc   = d->led_last_rc;
    UCHAR    prev_mode = d->led_mode;
    NTSTATUS rc        = STATUS_UNSUCCESSFUL;
    UCHAR    new_mode  = OP3B_LED_MODE_NONE;

    if (desired == Op3LedOff && prev_mode == OP3B_LED_MODE_SPMI) {
        /* If Tier 2 SPMI lit the LED, shut it off directly via SPMI so it always clears cleanly. */
        rc = op3b_spmi_apply_led(d, Op3LedOff);
        if (NT_SUCCESS(rc)) {
            new_mode = OP3B_LED_MODE_SPMI;
        }
    } else {
        /* Tier 1: Official HWN0 (ACPI\QCOM24A3\0) IOCTL_HWN_SET_STATE */
        ULONG hwn_step = 0U;
        NTSTATUS hwn_rc = op3b_hwn_apply_led(desired, &hwn_step);
        d->led_hwn_rc   = hwn_rc;
        d->led_hwn_step = hwn_step;
        if (NT_SUCCESS(hwn_rc)) {
            rc       = STATUS_SUCCESS;
            new_mode = OP3B_LED_MODE_HWN0;
        } else {
            /* Tier 2: Automatic Direct PMI8994 SPMI fallback (PPID 0x03B1..0x03B3 + 0x03D0) */
            NTSTATUS spmi_rc = op3b_spmi_apply_led(d, desired);
            if (NT_SUCCESS(spmi_rc)) {
                rc       = STATUS_SUCCESS;
                new_mode = OP3B_LED_MODE_SPMI;
            } else {
                rc = spmi_rc;
            }
        }
    }

    d->led_last_rc = rc;
    d->led_mode    = new_mode;

    BOOLEAN log_led = 0U;
    if (NT_SUCCESS(rc)) {
        d->led_applied_state = (UCHAR)desired;
        d->led_updates++;
        log_led = 1U;
    } else if (!d->led_logged_once || rc != prev_rc) {
        log_led = 1U;
    }

    if (log_led && d->log_updates < 64U) {
        d->led_logged_once = 1U;
        d->log_updates++;
        HANDLE hk = reg_open_params();
        if (hk) {
            reg_set_dword(hk, L"LedState",   (ULONG)d->led_applied_state);
            reg_set_dword(hk, L"LedMode",    (ULONG)d->led_mode);
            reg_set_dword(hk, L"LedRc",      (ULONG)d->led_last_rc);
            reg_set_dword(hk, L"LedHwnRc",   (ULONG)d->led_hwn_rc);
            reg_set_dword(hk, L"LedHwnStep", d->led_hwn_step);
            reg_set_dword(hk, L"LedSpmiRc",  d->led_spmi_rc);
            reg_set_dword(hk, L"LedUpdates", d->led_updates);
            ZwFlushKey(hk);
            ZwClose(hk);
        }
    }
}

static void op3b_poll_once(OP3B_DEV_EXT *d, BOOLEAN allow_notify) {
    OP3B_RAW_SAMPLE raw;
    op3b_read_hardware(d, &raw);

    OP3B_STATE snap;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    BOOLEAN notify = op3b_update_state(&d->state, &raw);
    snap = d->state;
    d->last_raw = raw;
    KeReleaseSpinLock(&d->lock, old_irql);

    if (allow_notify && notify && d->class_data) {
        d->notify_count++;
        (void)BatteryClassStatusNotify(d->class_data);
    }

    /* Best-effort HWN0 RGB charging LED (background thread only, transition-gated) */
    if (allow_notify) {
        op3b_hwn_sync_led(d, &snap);
    }

    /* Zero-spam logging: flush ONLY on first sample or actual state/SOC/source change */
    BOOLEAN need_log = 0U;
    if (!d->logged_first) {
        need_log = 1U;
    } else if (snap.power_state != d->last_logged_ps ||
               snap.soc_pct != d->last_logged_soc ||
               snap.source != d->last_logged_src) {
        need_log = 1U;
    }
    if (need_log && d->log_updates < 64U) {
        d->logged_first    = 1U;
        d->last_logged_ps  = snap.power_state;
        d->last_logged_soc = snap.soc_pct;
        d->last_logged_src = snap.source;
        d->log_updates++;
        op3b_log_telemetry(d, &raw, &snap);
    }
}

/* PASSIVE_LEVEL display power setting callback (GUID_CONSOLE_DISPLAY_STATE):
 * Strictly zero I2C/SPMI/registry/locks — updates aligned 32-bit display_on
 * (single-copy atomic on ARMv7, zero LDREX/STREX) and signals disp_event. */
static NTSTATUS op3b_disp_power_cb(
    const OP3B_GUID *setting_guid,
    PVOID            value,
    ULONG            value_len,
    PVOID            ctx)
{
    (void)setting_guid;
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)ctx;
    if (!d || !value || value_len < sizeof(ULONG)) {
        return STATUS_SUCCESS;
    }
    ULONG state = *(const ULONG *)value;
    d->display_on = (state != 0U) ? 1U : 0U;
    d->disp_cb_count++;
    __asm__ volatile("dmb ish" ::: "memory");
    KeSetEvent(&d->disp_event, 0U, 0U);
    return STATUS_SUCCESS;
}

/* Has the cable come or gone since the last full poll? Two looks have to agree. */
static BOOLEAN op3b_cable_changed(OP3B_DEV_EXT *d) {
    LONGLONG pause = -300000LL; /* 30 ms */
    if (!d->obs_misc || !d->last_raw.misc_valid) return 0U;
    for (ULONG i = 0U; i < 2U; ++i) {
        UCHAR rt = 0U;
        if (i != 0U) (void)KeWaitForSingleObject(&d->stop_event, 0U, 0U, 0U, &pause);
        if (spmi_obs_readb(d->obs_misc, OP3B_REG_INT_RT_STS, &rt) != 0) return 0U;
        if (((rt ^ d->last_raw.misc_rt_sts) & OP3B_MISC_RT_POWER_OK) == 0U) return 0U;
    }
    return 1U;
}

static void op3b_poll_thread(PVOID ctx) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)ctx;
    OP3B_SCHED sched = { 0U, 0 };
    PVOID wait_objs[2];
    wait_objs[0] = &d->stop_event;
    wait_objs[1] = &d->disp_event;

    while (!d->stop_flag) {
        KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
        UCHAR ac_online = d->state.ac_online;
        KeReleaseSpinLock(&d->lock, old_irql);

        int wait_ms = op3b_sched_wait(&sched, d->display_on != 0U ? 1U : 0U, ac_online);
        LONGLONG wait_100ns = -((LONGLONG)wait_ms * 10000LL);
        NTSTATUS ws = KeWaitForMultipleObjects(
            2U,
            wait_objs,
            1U /* WaitAny */,
            0U /* Executive */,
            0U /* KernelMode */,
            0U /* Alertable = FALSE */,
            &wait_100ns,
            0);
        if (ws == STATUS_SUCCESS || d->stop_flag) {
            break;
        }
        if (ws == STATUS_WAIT_1 && d->display_on == 0U) {
            /* Display just turned off: loop immediately to enter 60s sleep
             * (when on battery) without issuing an extra I2C/SPMI poll. */
            sched.left_ms = 0;
            continue;
        }
        if (ws == STATUS_WAIT_1) {
            sched.left_ms = 0; /* display just turned on: poll now */
            sched.ticks++;
        } else if (!op3b_sched_due(&sched, wait_ms, op3b_cable_changed(d))) {
            continue;
        }
        op3b_poll_once(d, 1U);
    }
    (void)PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---- BATTC.SYS Miniclass Callbacks (non-blocking, spinlock-protected) ---- */
static NTSTATUS op3b_cb_query_tag(PVOID ctx, ULONG *out_tag) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)ctx;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    NTSTATUS st = op3b_query_tag(&d->state, out_tag);
    KeReleaseSpinLock(&d->lock, old_irql);
    return st;
}

static NTSTATUS op3b_cb_query_information(
    PVOID ctx,
    ULONG tag,
    OP3B_QUERY_INFO_LEVEL level,
    LONG  at_rate,
    PVOID buf,
    ULONG buf_len,
    ULONG *ret_len)
{
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)ctx;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    NTSTATUS st = op3b_query_information(&d->state, tag, level, at_rate, buf, buf_len, ret_len);
    KeReleaseSpinLock(&d->lock, old_irql);
    return st;
}

static NTSTATUS op3b_cb_query_status(PVOID ctx, ULONG tag, OP3B_BATTERY_STATUS *out_status) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)ctx;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    NTSTATUS st = op3b_query_status(&d->state, tag, out_status);
    KeReleaseSpinLock(&d->lock, old_irql);
    return st;
}

static NTSTATUS op3b_cb_set_status_notify(PVOID ctx, ULONG tag, OP3B_BATTERY_NOTIFY *notify) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)ctx;
    if (!notify) return STATUS_INVALID_DEVICE_REQUEST;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    NTSTATUS st;
    if (tag == OP3B_BATTERY_TAG_INVALID || tag != d->state.tag) {
        st = STATUS_NO_SUCH_DEVICE;
    } else {
        d->state.notify       = *notify;
        d->state.notify_armed = 1U;
        st = STATUS_SUCCESS;
    }
    KeReleaseSpinLock(&d->lock, old_irql);
    return st;
}

static NTSTATUS op3b_cb_disable_status_notify(PVOID ctx) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)ctx;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    d->state.notify_armed = 0U;
    KeReleaseSpinLock(&d->lock, old_irql);
    return STATUS_SUCCESS;
}

/* ---- Hardware lifecycle (init / teardown) ---- */
static void op3b_stop_hw(OP3B_DEV_EXT *d) {
    if (d->disp_cb_handle) {
        PVOID h = d->disp_cb_handle;
        d->disp_cb_handle = 0;
        (void)PoUnregisterPowerSettingCallback(h);
    }
    d->stop_flag = 1U;
    KeSetEvent(&d->stop_event, 0U, 0U);
    if (d->thread_obj) {
        KeWaitForSingleObject(d->thread_obj, 0U, 0U, 0U, 0);
        ObfDereferenceObject(d->thread_obj);
        d->thread_obj = 0;
    }
    /* Turn charging LED cleanly OFF on device stop/unload if we turned it ON. */
    if (d->led_applied_state != (UCHAR)Op3LedOff && d->led_applied_state != OP3B_LED_STATE_UNSET) {
        if (d->led_mode == OP3B_LED_MODE_SPMI) {
            (void)op3b_spmi_apply_led(d, Op3LedOff);
        } else {
            ULONG dummy_step = 0U;
            if (!NT_SUCCESS(op3b_hwn_apply_led(Op3LedOff, &dummy_step))) {
                (void)op3b_spmi_apply_led(d, Op3LedOff);
            }
        }
        d->led_applied_state = (UCHAR)Op3LedOff;
    }
    if (d->class_data) {
        PVOID cd = d->class_data;
        d->class_data = 0;
        (void)BatteryClassUnload(cd);
    }
    op3b_unmap_spmi_led(d);
    if (d->obs_chgr)   { MmUnmapIoSpace((PVOID)d->obs_chgr,   OP3B_SPMI_CH_MAP_SIZE); d->obs_chgr = 0; }
    if (d->obs_bat_if) { MmUnmapIoSpace((PVOID)d->obs_bat_if, OP3B_SPMI_CH_MAP_SIZE); d->obs_bat_if = 0; }
    if (d->obs_misc)   { MmUnmapIoSpace((PVOID)d->obs_misc,   OP3B_SPMI_CH_MAP_SIZE); d->obs_misc = 0; }
    if (d->obs_fg)     { MmUnmapIoSpace((PVOID)d->obs_fg,     OP3B_SPMI_CH_MAP_SIZE); d->obs_fg = 0; }
    if (d->qup6)       { MmUnmapIoSpace((PVOID)d->qup6,       OP3B_QUP6_SIZE);        d->qup6 = 0; }
    if (d->tlmm27_28)  { MmUnmapIoSpace((PVOID)d->tlmm27_28,  OP3B_TLMM_GPIO27_28_SIZE); d->tlmm27_28 = 0; }
    if (d->gcc)        { MmUnmapIoSpace((PVOID)d->gcc,        OP3B_GCC_SIZE);         d->gcc = 0; }
    d->qup_inited = 0U;
    d->hw_started = 0U;
}

static NTSTATUS op3b_start_hw(OP3B_DEV_EXT *d) {
    if (d->hw_started) return STATUS_SUCCESS;

    d->gcc       = (volatile ULONG *)MmMapIoSpaceEx(OP3B_GCC_PHYS, OP3B_GCC_SIZE, PAGE_READWRITE_NOCACHE);
    d->tlmm27_28 = (volatile ULONG *)MmMapIoSpaceEx(OP3B_TLMM_GPIO27_PHYS, OP3B_TLMM_GPIO27_28_SIZE, PAGE_READWRITE_NOCACHE);
    d->qup6      = (volatile ULONG *)MmMapIoSpaceEx(OP3B_QUP6_PHYS, OP3B_QUP6_SIZE, PAGE_READWRITE_NOCACHE);

    if (d->gcc) {
        d->clk_blsp1_before = (mmio_rd(d->gcc, OP3B_GCC_BRANCH_ENA_VOTE) >> 17) & 1U;
    }
    op3b_ensure_i2c6_pins(d, 1U);

    ULONG qup_rc = 0xEE01U;
    if (d->qup6 && op3b_ensure_qup6_clocks(d)) {
        if (qup_init_100khz(d->qup6) == 0) {
            d->qup_inited = 1U;
            qup_rc = 0U;
        } else {
            qup_rc = 0xEE02U;
        }
    }

    op3b_discover_spmi(d);

    /* Take initial telemetry sample BEFORE publishing GUID_DEVICE_BATTERY so the very
     * first IOCTL_BATTERY_QUERY_STATUS from Windows sees live BQ27541 + PMI8994 data. */
    op3b_poll_once(d, 0U);

    BATTERY_MINIPORT_INFO_V1_1 bmi;
    mem_zero(&bmi, sizeof(bmi));
    bmi.MajorVersion        = 1U;
    bmi.MinorVersion        = 1U;
    bmi.Context             = d;
    bmi.QueryTag            = op3b_cb_query_tag;
    bmi.QueryInformation    = op3b_cb_query_information;
    bmi.SetInformation      = 0;
    bmi.QueryStatus         = op3b_cb_query_status;
    bmi.SetStatusNotify     = op3b_cb_set_status_notify;
    bmi.DisableStatusNotify = op3b_cb_disable_status_notify;
    bmi.Pdo                 = d->pdo;
    bmi.DeviceName          = 0;
    bmi.Fdo                 = d->fdo;

    NTSTATUS bc_st = BatteryClassInitializeDevice(&bmi, &d->class_data);

    /* Register display-off power setting callback (Phase 1 idle hygiene: 5s -> 60s
     * when display_on==0 && !ac_online; immediate wake on display_on==1 or stop). */
    d->display_on    = 1U;
    d->disp_cb_count = 0U;
    d->disp_cb_handle = 0;
    KeInitializeEvent(&d->disp_event, 1U /* SynchronizationEvent */, 0U);
    d->disp_cb_rc = PoRegisterPowerSettingCallback(
        d->fdo,
        &k_guid_console_display_state,
        op3b_disp_power_cb,
        d,
        &d->disp_cb_handle);

    /* Record init breadcrumbs once */
    HANDLE hk = reg_open_params();
    if (hk) {
        reg_set_dword(hk, L"Stage",          NT_SUCCESS(bc_st) ? 3U : 0xE3U);
        reg_set_dword(hk, L"ClkBlsp1Before", d->clk_blsp1_before);
        reg_set_dword(hk, L"Gpio27Before",   d->gpio27_before);
        reg_set_dword(hk, L"Gpio28Before",   d->gpio28_before);
        reg_set_dword(hk, L"QupInitRc",      qup_rc);
        reg_set_dword(hk, L"PmiChgrApid",    (ULONG)d->apid_chgr);
        reg_set_dword(hk, L"PmiBatIfApid",   (ULONG)d->apid_bat_if);
        reg_set_dword(hk, L"PmiMiscApid",    (ULONG)d->apid_misc);
        reg_set_dword(hk, L"PmiFgApid",      (ULONG)d->apid_fg);
        reg_set_dword(hk, L"LedRgbApid",     (ULONG)d->apid_rgb);
        reg_set_dword(hk, L"LedLpgApids",    (((ULONG)(d->apid_lpg[2] & 0x3FFU)) << 20) |
                                             (((ULONG)(d->apid_lpg[1] & 0x3FFU)) << 10) |
                                             ((ULONG)(d->apid_lpg[0] & 0x3FFU)));
        reg_set_dword(hk, L"LedRgbType",     d->led_rgb_type);
        reg_set_dword(hk, L"BattClassRc",    (ULONG)bc_st);
        reg_set_dword(hk, L"DispCbRc",       (ULONG)d->disp_cb_rc);
        reg_set_dword(hk, L"DispOn",         d->display_on);
        reg_set_dword(hk, L"DispCbCount",    d->disp_cb_count);
        ZwFlushKey(hk);
        ZwClose(hk);
    }

    if (!NT_SUCCESS(bc_st)) {
        op3b_stop_hw(d);
        return bc_st;
    }

    /* Launch low-overhead 5s polling thread */
    d->stop_flag = 0U;
    KeInitializeEvent(&d->stop_event, 0U /* NotificationEvent */, 0U);
    HANDLE th = 0;
    NTSTATUS ts = PsCreateSystemThread(&th, 0x001F03FFU /* THREAD_ALL_ACCESS */, 0, 0, 0, op3b_poll_thread, d);
    if (NT_SUCCESS(ts) && th) {
        (void)ObReferenceObjectByHandle(th, 0x00100000U /* SYNCHRONIZE */, 0, 0U, &d->thread_obj, 0);
        ZwClose(th);
    }

    d->hw_started = 1U;
    return STATUS_SUCCESS;
}

/* ---- WDM IRP Dispatch Handlers ---- */
static NTSTATUS op3b_sync_completion(DEVICE_OBJECT *dev, IRP *irp, PVOID ctx) {
    (void)dev;
    (void)irp;
    KeSetEvent((KEVENT *)ctx, 0U, 0U);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS op3b_forward_sync(OP3B_DEV_EXT *d, IRP *irp) {
    KEVENT ev;
    KeInitializeEvent(&ev, 0U, 0U);
    io_copy_stack_to_next(irp);
    io_set_completion(irp, op3b_sync_completion, &ev);
    NTSTATUS st = IofCallDriver(d->lower_dev, irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, 0U, 0U, 0U, 0);
        st = irp->IoStatus.Status;
    }
    return st;
}

static NTSTATUS op3b_dispatch_create_close(DEVICE_OBJECT *dev, IRP *irp) {
    (void)dev;
    irp->IoStatus.Status      = STATUS_SUCCESS;
    irp->IoStatus.Information = 0U;
    IofCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

static NTSTATUS op3b_dispatch_ioctl(DEVICE_OBJECT *dev, IRP *irp) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)dev->DeviceExtension;
    if (d->class_data) {
        NTSTATUS st = BatteryClassIoctl(d->class_data, irp);
        if (st != STATUS_NOT_SUPPORTED) {
            return st;
        }
    }
    io_skip_stack(irp);
    return IofCallDriver(d->lower_dev, irp);
}

static NTSTATUS op3b_dispatch_pnp(DEVICE_OBJECT *dev, IRP *irp) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)dev->DeviceExtension;
    UCHAR minor = irp->CurrentStackLocation->MinorFunction;

    switch (minor) {
    case IRP_MN_START_DEVICE: {
        NTSTATUS st = op3b_forward_sync(d, irp);
        if (NT_SUCCESS(st)) {
            st = op3b_start_hw(d);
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
        op3b_stop_hw(d);
        irp->IoStatus.Status = STATUS_SUCCESS;
        io_skip_stack(irp);
        return IofCallDriver(d->lower_dev, irp);

    case IRP_MN_REMOVE_DEVICE: {
        op3b_stop_hw(d);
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

static NTSTATUS op3b_dispatch_power(DEVICE_OBJECT *dev, IRP *irp) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)dev->DeviceExtension;
    PoStartNextPowerIrp(irp);
    io_skip_stack(irp);
    return PoCallDriver(d->lower_dev, irp);
}

static NTSTATUS op3b_dispatch_sysctrl(DEVICE_OBJECT *dev, IRP *irp) {
    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)dev->DeviceExtension;
    io_skip_stack(irp);
    return IofCallDriver(d->lower_dev, irp);
}

static NTSTATUS op3b_add_device(DRIVER_OBJECT *drv, DEVICE_OBJECT *pdo) {
    DEVICE_OBJECT *fdo = 0;
    NTSTATUS st = IoCreateDevice(
        drv,
        (ULONG)sizeof(OP3B_DEV_EXT),
        0,
        FILE_DEVICE_BATTERY,
        FILE_DEVICE_SECURE_OPEN,
        0U,
        &fdo);
    if (!NT_SUCCESS(st) || !fdo) {
        return NT_SUCCESS(st) ? STATUS_INSUFFICIENT_RESOURCES : st;
    }

    OP3B_DEV_EXT *d = (OP3B_DEV_EXT *)fdo->DeviceExtension;
    mem_zero(d, sizeof(*d));
    d->fdo = fdo;
    d->pdo = pdo;
    d->led_applied_state = OP3B_LED_STATE_UNSET;
    d->display_on        = 1U;
    d->disp_cb_rc        = STATUS_NOT_SUPPORTED;
    KeInitializeSpinLock(&d->lock);
    KeInitializeEvent(&d->stop_event, 0U, 0U);
    KeInitializeEvent(&d->disp_event, 1U /* SynchronizationEvent */, 0U);
    op3b_state_init(&d->state);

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

static void op3b_unload(DRIVER_OBJECT *drv) {
    (void)drv;
}

NTSTATUS DriverEntry(DRIVER_OBJECT *drv, UNICODE_STRING *reg_path) {
    (void)reg_path;
    drv->DriverUnload                   = op3b_unload;
    drv->DriverExtension->AddDevice     = op3b_add_device;
    drv->MajorFunction[IRP_MJ_CREATE]         = op3b_dispatch_create_close;
    drv->MajorFunction[IRP_MJ_CLOSE]          = op3b_dispatch_create_close;
    drv->MajorFunction[IRP_MJ_CLEANUP]        = op3b_dispatch_create_close;
    drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = op3b_dispatch_ioctl;
    drv->MajorFunction[IRP_MJ_POWER]          = op3b_dispatch_power;
    drv->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = op3b_dispatch_sysctrl;
    drv->MajorFunction[IRP_MJ_PNP]            = op3b_dispatch_pnp;

    reg_log_single_dword(L"Stage", 1U);
    return STATUS_SUCCESS;
}
