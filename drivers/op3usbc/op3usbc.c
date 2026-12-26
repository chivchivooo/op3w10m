/*
 * op3usbc.sys - USB accessories (OTG) for the OnePlus 3 on Windows 10 Mobile (ARM32, WDM).
 *
 * Windows keeps the USB port of this phone in the device role: nothing watches the Type-C chip and nothing
 * feeds the port. This driver does both. When a mouse, a flash drive or a hub is plugged in, it asks the
 * role switch driver of Windows for the host role and switches on 5 V. When it is unplugged, everything
 * goes back and the phone is a USB device for a PC again.
 *
 * Hardware, recorded on the phone with the OnePlus kernel:
 *   FUSB301 Type-C chip, I2C7 (BLSP2 QUP1), address 0x21. TYPE 0x08: a PC or charger, 0x10: an accessory.
 *   PMI8996 GPIO 6 is the ID line of the chip: low while an accessory is attached.
 *   PMI8996 charger: 5 V on is bit 0 of 0x21242, after bit 2 of 0x211F6 and 20 ms.
 *
 * Changing the role: the Windows role driver writes to the USB controller when the new role starts, without
 * asking whether the block has power. Power belongs to the old role and is taken away at about the same
 * time. If it is gone first, the write never ends and the phone freezes. So the old role is ended first, then
 * this driver switches the block on and only then asks for the new role.
 *
 * Sometimes the device role comes up dead: Windows believes in the cable, but the PC never speaks to the phone,
 * and replugging does not help. If a PC cable is in, the controller has power and got no address from a PC for
 * 10 s, the device role is started anew, the same careful way. A mark in the registry is set meanwhile: should
 * the phone freeze over it, the next start finds the mark and never tries again (Parameters\Restarting = 0
 * allows it again).
 *
 * 5 V is switched on only if the chip reports an accessory and there is no voltage on the port. It goes off
 * first on unplugging, on a fault, when the driver stops and when the system powers down.
 */
#include <stdint.h>

typedef int32_t  NTSTATUS, LONG;
typedef uint8_t  UCHAR, BOOLEAN;
typedef uint16_t USHORT, WCHAR;
typedef uint32_t ULONG;
typedef int64_t  LONGLONG;
typedef uint64_t ULONGLONG;
typedef void    *PVOID, *HANDLE;

#define NT_SUCCESS(s)                    ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS                   ((NTSTATUS)0)
#define STATUS_PENDING                   ((NTSTATUS)0x00000103)
#define STATUS_NO_SUCH_DEVICE            ((NTSTATUS)0xC000000E)
#define STATUS_MORE_PROCESSING_REQUIRED  ((NTSTATUS)0xC0000016)
#define STATUS_INSUFFICIENT_RESOURCES    ((NTSTATUS)0xC000009A)
#define STATUS_IO_DEVICE_ERROR           ((NTSTATUS)0xC0000185)

/* ---- WDM structures, ARM32 offsets ---- */
struct _DRIVER_OBJECT; struct _DEVICE_OBJECT; struct _IRP;
typedef NTSTATUS (*DISPATCH)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef NTSTATUS (*COMPLETION)(struct _DEVICE_OBJECT *, struct _IRP *, PVOID);

typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING;
typedef struct { ULONG Length; HANDLE Root; UNICODE_STRING *Name; ULONG Attributes; PVOID Sd, Qos; } OBJECT_ATTRIBUTES;
typedef struct { NTSTATUS Status; ULONG Information; } IO_STATUS_BLOCK;
typedef struct { ULONG Raw[4]; } KEVENT;
typedef struct { ULONG Data1; USHORT Data2, Data3; UCHAR Data4[8]; } GUID;

typedef struct {
    struct _DRIVER_OBJECT *DriverObject;
    NTSTATUS (*AddDevice)(struct _DRIVER_OBJECT *, struct _DEVICE_OBJECT *);
} DRIVER_EXTENSION;
typedef struct _DRIVER_OBJECT {
    UCHAR             Pad0[0x18];
    DRIVER_EXTENSION *DriverExtension;                  /* +0x18 */
    UCHAR             Pad1[0x18];
    void            (*DriverUnload)(struct _DRIVER_OBJECT *); /* +0x34 */
    DISPATCH          MajorFunction[28];                /* +0x38 */
} DRIVER_OBJECT;
typedef struct _DEVICE_OBJECT {
    UCHAR Pad0[0x1C];
    ULONG Flags;                                        /* +0x1C */
    UCHAR Pad1[8];
    PVOID DeviceExtension;                              /* +0x28 */
} DEVICE_OBJECT;
typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction, MinorFunction, Flags, Control;
    ULONG Pad;
    struct { ULONG Context, Type, State, Action; } Power; /* +0x08 */
    DEVICE_OBJECT *DeviceObject;                        /* +0x18 */
    PVOID          FileObject;
    COMPLETION     Completion;
    PVOID          Context;
} IO_STACK_LOCATION;
typedef struct _IRP {
    UCHAR              Pad0[0x18];
    IO_STATUS_BLOCK    IoStatus;                        /* +0x18 */
    UCHAR              RequestorMode;
    BOOLEAN            PendingReturned;
    char               StackCount, CurrentLocation;     /* +0x23 */
    UCHAR              Pad2[0x3C];
    IO_STACK_LOCATION *Stack;                           /* +0x60 */
} IRP;
_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28 && __builtin_offsetof(IRP, IoStatus) == 0x18, "ARM32 layout");
_Static_assert(__builtin_offsetof(IRP, CurrentLocation) == 0x23 && __builtin_offsetof(IRP, Stack) == 0x60, "ARM32 layout");
_Static_assert(__builtin_offsetof(DRIVER_OBJECT, DriverUnload) == 0x34, "ARM32 layout");
_Static_assert(__builtin_offsetof(DEVICE_OBJECT, DeviceExtension) == 0x28, "ARM32 layout");

#define IRP_MJ_CREATE            0x00
#define IRP_MJ_CLOSE             0x02
#define IRP_MJ_CLEANUP           0x12
#define IRP_MJ_POWER             0x16
#define IRP_MJ_SYSTEM_CONTROL    0x17
#define IRP_MJ_PNP               0x1B
#define IRP_MN_START_DEVICE      0x00
#define IRP_MN_QUERY_REMOVE      0x01
#define IRP_MN_REMOVE_DEVICE     0x02
#define IRP_MN_CANCEL_REMOVE     0x03
#define IRP_MN_STOP_DEVICE       0x04
#define IRP_MN_QUERY_STOP        0x05
#define IRP_MN_CANCEL_STOP       0x06
#define IRP_MN_SURPRISE_REMOVAL  0x17
#define IRP_MN_SET_POWER         0x02
#define SYSTEM_POWER_STATE       0U
#define POWER_SYSTEM_WORKING     1U

#define IMPORT __declspec(dllimport)
IMPORT NTSTATUS IoCreateDevice(DRIVER_OBJECT *, ULONG, UNICODE_STRING *, ULONG, ULONG, BOOLEAN, DEVICE_OBJECT **);
IMPORT DEVICE_OBJECT *IoAttachDeviceToDeviceStack(DEVICE_OBJECT *, DEVICE_OBJECT *);
IMPORT void     IoDetachDevice(DEVICE_OBJECT *);
IMPORT void     IoDeleteDevice(DEVICE_OBJECT *);
IMPORT NTSTATUS IoGetDeviceInterfaces(const GUID *, DEVICE_OBJECT *, ULONG, WCHAR **);
IMPORT NTSTATUS IofCallDriver(DEVICE_OBJECT *, IRP *);
IMPORT void     IofCompleteRequest(IRP *, char);
IMPORT NTSTATUS PoCallDriver(DEVICE_OBJECT *, IRP *);
IMPORT void     PoStartNextPowerIrp(IRP *);
typedef NTSTATUS (*SETTING_CALLBACK)(const GUID *, PVOID, ULONG, PVOID);
IMPORT NTSTATUS PoRegisterPowerSettingCallback(DEVICE_OBJECT *, const GUID *, SETTING_CALLBACK, PVOID, PVOID *);
IMPORT NTSTATUS PoUnregisterPowerSettingCallback(PVOID);
IMPORT void     KeInitializeEvent(KEVENT *, ULONG, BOOLEAN);
IMPORT ULONG    KeSetEvent(KEVENT *, ULONG, BOOLEAN);
IMPORT NTSTATUS KeWaitForSingleObject(PVOID, ULONG, UCHAR, BOOLEAN, LONGLONG *);
IMPORT NTSTATUS KeWaitForMultipleObjects(ULONG, PVOID *, ULONG, ULONG, UCHAR, BOOLEAN, LONGLONG *, PVOID);
IMPORT NTSTATUS KeDelayExecutionThread(UCHAR, BOOLEAN, LONGLONG *);
IMPORT ULONGLONG KeQueryInterruptTime(void);
IMPORT void     KeInitializeSpinLock(ULONG *);
IMPORT ULONG    KeAcquireSpinLockRaiseToDpc(ULONG *);
IMPORT void     KeReleaseSpinLock(ULONG *, ULONG);
IMPORT void     KeStallExecutionProcessor(ULONG);
IMPORT PVOID    MmMapIoSpaceEx(ULONGLONG, ULONG, ULONG);
IMPORT void     MmUnmapIoSpace(PVOID, ULONG);
IMPORT NTSTATUS PsCreateSystemThread(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, HANDLE, PVOID, void (*)(PVOID), PVOID);
IMPORT NTSTATUS PsTerminateSystemThread(NTSTATUS);
IMPORT NTSTATUS ObReferenceObjectByHandle(HANDLE, ULONG, PVOID, UCHAR, PVOID *, PVOID);
IMPORT void     ObfDereferenceObject(PVOID);
IMPORT NTSTATUS ZwCreateFile(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, IO_STATUS_BLOCK *, LONGLONG *, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
IMPORT NTSTATUS ZwDeviceIoControlFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *, ULONG, PVOID, ULONG, PVOID, ULONG);
IMPORT NTSTATUS ZwCreateKey(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, ULONG, UNICODE_STRING *, ULONG, ULONG *);
IMPORT NTSTATUS ZwOpenKey(HANDLE *, ULONG, OBJECT_ATTRIBUTES *);
IMPORT NTSTATUS ZwSetValueKey(HANDLE, UNICODE_STRING *, ULONG, ULONG, PVOID, ULONG);
IMPORT NTSTATUS ZwQueryValueKey(HANDLE, UNICODE_STRING *, ULONG, PVOID, ULONG, ULONG *);
IMPORT NTSTATUS ZwDeleteValueKey(HANDLE, UNICODE_STRING *);
IMPORT NTSTATUS ZwFlushKey(HANDLE);
IMPORT NTSTATUS ZwClose(HANDLE);
IMPORT void     RtlInitUnicodeString(UNICODE_STRING *, const WCHAR *);
IMPORT void     ExFreePoolWithTag(PVOID, ULONG);

/* ---- USB role switch of Windows (urscx01000.sys) ---- */
#define IOCTL_ROLE_SET           0x002A000CU
#define IOCTL_ROLE_CURRENT       0x002A0010U
#define ROLE_HOST                1U
#define ROLE_NONE                4U
#define ROLE_DEFAULT             5U      /* as in Control\usb (device), and forgets the role saved below */
static const GUID g_role_switch = { 0x5E837B9CU, 0x19BAU, 0x43FCU, { 0xB8U, 0xDDU, 0x84U, 0x9EU, 0x62U, 0x93U, 0xE5U, 0x43U } };
static const GUID g_display     = { 0x6FE69556U, 0x704AU, 0x47A0U, { 0x8FU, 0x24U, 0xC2U, 0x8DU, 0x93U, 0x6FU, 0xDAU, 0x47U } };
#define KEY_ROLE L"\\Registry\\Machine\\System\\CurrentControlSet\\Enum\\ACPI\\QCOM24B6\\2&daba3ff&0\\Device Parameters"
#define KEY_LOG  L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\op3usbc\\Parameters"

/* ---- FUSB301 ---- */
#define FUSB_ADDRESS             0x21U
#define FUSB_ID                  0x01U   /* 0x10..0x1F */
#define FUSB_MODES               0x02U
#define   MODES_SINK             0x04U   /* looks for a PC only */
#define   MODES_DUAL             0x20U   /* looks for a PC and for accessories, as the OnePlus kernel sets it */
#define FUSB_STATUS              0x11U
#define   STATUS_ATTACH          0x01U
#define FUSB_TYPE                0x12U
#define   TYPE_ACCESSORY         0x10U
#define   TYPE_PC                0x08U   /* or a charger */
/* 0x13, the interrupt register, is never read: reading clears it. */

/* ---- PMI8996 registers ---- */
enum { P_OTG, P_BATIF, P_USB, P_ID, P_COUNT };
static const USHORT g_ppid[P_COUNT] = { 0x0211U, 0x0212U, 0x0213U, 0x02C5U };
static const UCHAR  g_type[P_COUNT] = { 0x02U, 0x02U, 0x02U, 0x10U };
#define REG_TYPE                 0x04U
#define REG_RT_STATUS            0x10U
#define   USB_PRESENT            0x06U   /* 0x213: source detected, over-voltage */
#define   OTG_FAULT              0x18U   /* 0x213: failed, over-current */
#define USB_INPUT                0x0DU
#define   USB_INPUT_RANGE        0x38U
#define BATIF_CMD_CHG            0x42U
#define   CMD_OTG                0x01U
#define REG_SEC_ACCESS           0xD0U
#define   SEC_UNLOCK             0xA5U
#define OTG_CFG                  0xF1U
#define   OTG_CFG_MASK           0x0CU
#define   OTG_CFG_BY_COMMAND     0x08U
#define OTG_ICFG                 0xF3U
#define   OTG_ICFG_LIMIT         0x03U
#define OTG_TRIM                 0xF6U
#define   TRIM_NO_PULSE_SKIP     0x04U
#define GPIO_MODE                0x40U
#define GPIO_ENABLE              0x46U

/* ---- MSM8996 ---- */
#define SPMI_CORE                0x0400F000ULL
#define SPMI_WRITE               0x04400000ULL
#define SPMI_READ                0x04C00000ULL
#define SPMI_CHANNELS            512U
#define GCC_BASE                 0x00300000ULL
#define GCC_SIZE                 0x00084000U
#define GCC_BLSP2_AHB            0x25004U
#define GCC_QUP1_BRANCH          0x26008U
#define GCC_QUP1_SOURCE          0x26020U
#define GCC_VOTE                 0x52004U
#define GCC_USB_POWER            0x0F004U
#define   POWER_COLLAPSE         1U
#define   POWER_IS_ON            0x80000000U
#define GCC_USB_MASTER           0x0F008U
#define   VOTE_BLSP2_AHB         (1U << 15)
#define TLMM_GPIO55              0x01047000ULL   /* 0x01010000 + 55 * 0x1000; GPIO 56 is the next page */
#define   PIN_I2C7               0x0FU           /* function 3, pull-up, 2 mA */
#define   PIN_MASK               0x3CU
#define QUP1_BASE                0x075B5000ULL
#define XHCI_BASE                0x06A00000ULL
#define XHCI_PORT                0x400U          /* after the capability registers; 16 bytes per port */
#define   PORT_CONNECTED         1U
#define DEVICE_BASE              0x06A0C000ULL   /* the same controller as a USB device */
#define DWC_GCTL                 0x110U
#define DWC_PHY                  0x200U
#define DWC_CONFIG               0x700U
#define   PC_ADDRESS             0x3F8U          /* given by the PC, 0 until then */
#define DWC_CONTROL              0x704U
#define DWC_STATUS               0x70CU
#define WRAPPER_BASE             0x06AF8000ULL
#define WRAPPER_PHY              0x810U
#define   CABLE_IS_IN            (1U << 20)      /* set by op3touch.sys, up to 0.3 s after the power */
#define PAGE                     0x1000U
#define MAP_RO                   0x202U
#define MAP_RW                   0x204U

#define QUP_CONFIG               0x000U
#define QUP_STATE                0x004U
#define QUP_IO_MODE              0x008U
#define QUP_SW_RESET             0x00CU
#define QUP_OPERATIONAL          0x018U
#define QUP_ERROR_EN             0x020U
#define QUP_OPERATIONAL_MASK     0x028U
#define QUP_OUT_FIFO             0x110U
#define QUP_WRITE_COUNT          0x150U
#define QUP_READ_COUNT           0x208U
#define QUP_IN_FIFO              0x218U
#define QUP_I2C_CLOCK            0x400U
#define QUP_I2C_STATUS           0x404U
#define QUP_I2C_MASTER           0x408U
#define   QUP_VALID              4U
#define   QUP_RUN                1U
#define   QUP_PAUSE              3U
#define   QUP_PACK               0xC000U
#define   OUT_BUSY               0x10U
#define   IN_READY               0x20U
#define   I2C_ERRORS             0x038000FCU
#define   I2C_100KHZ             0x35DU
#define TAG_START                0x100U
#define TAG_DATA                 0x200U
#define TAG_STOP                 0x300U
#define TAG_READ                 0x400U

/* ---- Timing ---- */
#define MS                       10000LL
#define POLL_IDLE                (400 * MS)
#define POLL_HOST                (100 * MS)
#define DEBOUNCE                 (60 * MS)
#define BOOST_SOFT_START         (20 * MS)
#define BOOST_SETTLE             (60 * MS)
#define BOOST_DISCHARGE          (40 * MS)
#define OLD_ROLE_MIN             (600 * MS)      /* time for the old role to go */
#define OLD_ROLE_QUIET           6U              /* that many looks in a row without power */
#define OLD_ROLE_LOOKS           40U
#define LOOK                     (100 * MS)
#define EMPTY_LOOKS              30U             /* 3 s without a device on the port: ask the chip again */
#define EMPTY_LOOKS_LATER        300U            /* an empty adapter stays attached: 30 s */
#define CHIP_LOOKS               5U
#define MAX_FAULTS               3U
#define FAULT_MEMORY             (5000 * MS)   /* after that long without a fault the count starts again */
#define MAX_BACK_TRIES           3U
#define MAX_ROLE_TRIES           75U     /* 30 s */
#define SETTLED                  (25000 * MS)    /* after the start of Windows; its USB driver gives up at 18 s */
#define SILENT_LOOKS             25U     /* 10 s with a cable and without a word from the PC */
#define MAX_RESTARTS             2U      /* until the next start of Windows */
#define RESTART_LOOKS            300U    /* 30 s, then it is looked at less often */
#define CABLE_LOOKS              10U
#define MAX_LOST                 5U      /* unreadable polls in a row before an accessory counts as gone */

/* ---- Log: Parameters\Log, 64 entries of 8 bytes, oldest first ---- */
enum {
    EV_START = 1, EV_CHIP, EV_CHIP_FAIL, EV_GPIO, EV_PMIC_FAIL, EV_ROLE, EV_ROLE_FAIL, EV_ATTACH, EV_BOOST_ON,
    EV_BOOST_OFF, EV_BOOST_REFUSED, EV_BOOST_FAIL, EV_FAULT, EV_LATCHED, EV_DETACH, EV_STOP, EV_CONFIG, EV_LEFTOVER, EV_ASLEEP,
    EV_ROLE_ASKED, EV_POWER, EV_STATE, EV_PROBE, EV_LINKED, EV_SILENT, EV_RESTARTED, EV_RESTART_OFF
};
#define LOG_ENTRIES 64U
typedef struct { ULONG Time; USHORT Event, Value; } LOG_ENTRY;

typedef struct {
    DEVICE_OBJECT  *Self, *Lower;
    KEVENT          Stop, Display;
    PVOID           Thread, DisplayCallback;
    ULONG           SpmiLock;
    volatile ULONG *Gcc, *Pins, *Qup, *Xhci, *Device, *Wrapper;
    volatile ULONG *Read[P_COUNT], *Write[P_COUNT];
    LOG_ENTRY       Log[LOG_ENTRIES];
    ULONG           LogCount;
    volatile ULONG  DisplayOn, Asleep, Boost;           /* Boost: 5 V are on, or may be */
    UCHAR           Started, PmicReady, ChipReady, IdLine, RoleKnown, LogDirty;
    UCHAR           Host;                               /* Windows has the host role */
    UCHAR           Latched;                            /* no further tries with 5 V until unplugged */
    UCHAR           Ignore;                             /* Windows refused the host role: wait for unplugging */
    UCHAR           Faults, Lost, RoleTries, BackTries, ChipLooks;
    USHORT          State;                              /* STATUS and TYPE as last logged */
    UCHAR           ChipAsked;                          /* in this poll */
    UCHAR           Linked;                             /* a PC gave the phone an address since the cable came */
    UCHAR           Tried;                              /* restarted for this cable already */
    UCHAR           Restarts;
    UCHAR           NoRole;                             /* the device role is ended and not started again yet */
    UCHAR           Marked, RestartOff;
    ULONG           Silent, Quiet, Looks;
    ULONG           Empty, EmptyLimit;
    ULONGLONG       LastFault;
} USBC;

static void clear(volatile PVOID p, ULONG n) {
    for (volatile UCHAR *b = p; n--; ) *b++ = 0U;
}
static void sleep(LONGLONG t) {
    t = -t;
    KeDelayExecutionThread(0, 0, &t);
}
static ULONG rd(const volatile ULONG *b, ULONG r) { return b[r >> 2]; }
static void wr(volatile ULONG *b, ULONG r, ULONG v) {
    b[r >> 2] = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

/* ---- Registry ---- */
static HANDLE key_open(const WCHAR *path, BOOLEAN create) {
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa = { sizeof(oa), 0, &name, 0x240U, 0, 0 };   /* case insensitive, kernel handle */
    HANDLE k = 0;
    RtlInitUnicodeString(&name, path);
    NTSTATUS st = create ? ZwCreateKey(&k, 0x20006U, &oa, 0U, 0, 0U, 0) : ZwOpenKey(&k, 0x20006U, &oa);
    return NT_SUCCESS(st) ? k : 0;
}

static void event(USBC *u, ULONG code, ULONG value) {
    LOG_ENTRY *last = u->LogCount ? &u->Log[u->LogCount - 1U] : 0;
    if (last && last->Event == code && last->Value == (USHORT)value) return;    /* a retry that fails the same way */
    if (u->LogCount == LOG_ENTRIES) {
        for (ULONG i = 1U; i < LOG_ENTRIES; ++i) u->Log[i - 1U] = u->Log[i];
        u->LogCount--;
    }
    LOG_ENTRY *e = &u->Log[u->LogCount++];
    e->Time = (ULONG)(KeQueryInterruptTime() >> 13);    /* 0.8192 ms units: no 64-bit division here */
    e->Event = (USHORT)code;
    e->Value = (USHORT)value;
    u->LogDirty = 1U;
}

static void log_save(USBC *u) {
    if (!u->LogDirty) return;
    HANDLE k = key_open(KEY_LOG, 1);
    if (!k) return;
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, L"Log");
    if (NT_SUCCESS(ZwSetValueKey(k, &name, 0U, 3U, u->Log, u->LogCount * sizeof(LOG_ENTRY)))) u->LogDirty = 0U;
    ZwFlushKey(k);
    ZwClose(k);
}

static void value_save(const WCHAR *what, ULONG type, PVOID data, ULONG size) {
    HANDLE k = key_open(KEY_LOG, 1);
    if (!k) return;
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, what);
    ZwSetValueKey(k, &name, 0U, type, data, size);
    ZwFlushKey(k);
    ZwClose(k);
}

/* The mark that a restart of the device role is under way. */
static void mark(USBC *u, ULONG on) {
    u->Marked = (UCHAR)on;
    value_save(L"Restarting", 4U, &on, 4U);
}

static BOOLEAN mark_left(void) {
    struct { ULONG Index, Type, Length, Data[2]; } v = { 0U, 0U, 0U, { 0U, 0U } };
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa = { sizeof(oa), 0, &name, 0x240U, 0, 0 };
    HANDLE k = 0;
    ULONG n = 0U;
    RtlInitUnicodeString(&name, KEY_LOG);
    if (!NT_SUCCESS(ZwOpenKey(&k, 0x20019U, &oa))) return 0;
    RtlInitUnicodeString(&name, L"Restarting");
    NTSTATUS st = ZwQueryValueKey(k, &name, 2U, &v, sizeof(v), &n);
    ZwClose(k);
    return NT_SUCCESS(st) && v.Length == 4U && v.Data[0] != 0U;
}

/* ---- Power chip registers through the SPMI arbiter. Any IRQL up to DISPATCH. ---- */
static BOOLEAN spmi(USBC *u, volatile ULONG *ch, ULONG command, UCHAR *value) {
    BOOLEAN ok = 0;
    ULONG irql = KeAcquireSpinLockRaiseToDpc(&u->SpmiLock);
    /* Checked under the lock: once a power request has set Asleep, nothing can switch 5 V on any more. */
    if (u->Asleep && ch == u->Write[P_BATIF] && (*value & CMD_OTG)) {
        KeReleaseSpinLock(&u->SpmiLock, irql);
        return 0;
    }
    if (!(command >> 27)) wr(ch, 0x10U, *value);
    wr(ch, 0x00U, command);
    for (ULONG i = 0U; i < 100U; ++i) {
        KeStallExecutionProcessor(1U);
        ULONG st = rd(ch, 0x08U);
        if (!st) continue;
        ok = (st & 0x0FU) == 1U;
        if (ok && (command >> 27)) *value = (UCHAR)rd(ch, 0x18U);
        break;
    }
    KeReleaseSpinLock(&u->SpmiLock, irql);
    return ok;
}

/* op3touch and op3batt read through the same channels without a common lock, so a value counts only if it
 * is read three times in a row. */
static BOOLEAN pm_read(USBC *u, ULONG p, ULONG reg, UCHAR *value) {
    UCHAR v = 0U, last = 0U;
    ULONG same = 0U;
    if (!u->Read[p]) return 0;
    for (ULONG i = 0U; i < 12U; ++i) {
        if (!spmi(u, u->Read[p], (1U << 27) | (reg << 4), &v)) { same = 0U; continue; }
        same = (same && v == last) ? same + 1U : 1U;
        last = v;
        if (same == 3U) { *value = v; return 1; }
    }
    return 0;
}

static BOOLEAN pm_write(USBC *u, ULONG p, ULONG reg, ULONG value) {
    UCHAR v = (UCHAR)value;
    return u->Write[p] && spmi(u, u->Write[p], reg << 4, &v);
}

/* Changes the bits in mask and checks the result. */
static BOOLEAN pm_change(USBC *u, ULONG p, ULONG reg, ULONG mask, ULONG bits) {
    UCHAR v;
    for (ULONG i = 0U; i < 3U; ++i) {
        if (!pm_read(u, p, reg, &v)) continue;
        if ((v & mask) == bits) return 1;
        if (reg >= 0xF0U && !pm_write(u, p, REG_SEC_ACCESS, SEC_UNLOCK)) continue;
        pm_write(u, p, reg, (v & ~mask) | bits);
    }
    return pm_read(u, p, reg, &v) && (v & mask) == bits;
}

static BOOLEAN pmic_setup(USBC *u) {
    USHORT ch[P_COUNT] = { 0xFFFFU, 0xFFFFU, 0xFFFFU, 0xFFFFU };
    volatile ULONG *core = MmMapIoSpaceEx(SPMI_CORE, PAGE, MAP_RO);
    if (!core) return 0;
    if (rd(core, 0U) >= 0x20010000U) {
        for (ULONG c = 0U; c < SPMI_CHANNELS; ++c) {
            ULONG ppid = (rd(core, 0x800U + 4U * c) >> 8) & 0xFFFU;
            for (ULONG p = 0U; p < P_COUNT; ++p) if (ppid == g_ppid[p]) ch[p] = (USHORT)c;
        }
    }
    MmUnmapIoSpace((PVOID)core, PAGE);
    for (ULONG p = 0U; p < P_COUNT; ++p) {
        UCHAR type = 0U;
        if (ch[p] == 0xFFFFU) return 0;
        u->Read[p] = MmMapIoSpaceEx(SPMI_READ + 0x8000ULL * ch[p], PAGE, MAP_RW);
        if (!pm_read(u, p, REG_TYPE, &type) || type != g_type[p]) return 0;
    }
    /* Only these two are ever written. */
    u->Write[P_OTG]   = MmMapIoSpaceEx(SPMI_WRITE + 0x8000ULL * ch[P_OTG], PAGE, MAP_RW);
    u->Write[P_BATIF] = MmMapIoSpaceEx(SPMI_WRITE + 0x8000ULL * ch[P_BATIF], PAGE, MAP_RW);
    return u->Write[P_OTG] && u->Write[P_BATIF];
}

/* ---- I2C7, 100 kHz, polled ---- */
static BOOLEAN clocks_on(USBC *u, BOOLEAN *voted) {
    volatile ULONG *g = u->Gcc;
    *voted = 0;
    if (!(rd(g, GCC_VOTE) & VOTE_BLSP2_AHB)) {
        ULONG irql = KeAcquireSpinLockRaiseToDpc(&u->SpmiLock);
        wr(g, GCC_VOTE, rd(g, GCC_VOTE) | VOTE_BLSP2_AHB);
        KeReleaseSpinLock(&u->SpmiLock, irql);
        *voted = 1;
    }
    if (rd(g, GCC_QUP1_SOURCE) & 0x80000000U) {         /* source off: 19.2 MHz crystal */
        wr(g, GCC_QUP1_SOURCE + 4U, 0U);
        wr(g, GCC_QUP1_SOURCE, rd(g, GCC_QUP1_SOURCE) | 1U);
        for (ULONG i = 0U; i < 500U && (rd(g, GCC_QUP1_SOURCE) & 1U); ++i) KeStallExecutionProcessor(1U);
    }
    wr(g, GCC_QUP1_BRANCH, rd(g, GCC_QUP1_BRANCH) | 1U);
    for (ULONG i = 0U; i < 500U; ++i) {
        if (!((rd(g, GCC_BLSP2_AHB) | rd(g, GCC_QUP1_BRANCH)) & 0x80000000U)) return 1;
        KeStallExecutionProcessor(1U);
    }
    return 0;
}

static void clocks_off(USBC *u, BOOLEAN voted) {
    volatile ULONG *g = u->Gcc;
    wr(g, GCC_QUP1_BRANCH, rd(g, GCC_QUP1_BRANCH) & ~1U);
    if (voted) {
        ULONG irql = KeAcquireSpinLockRaiseToDpc(&u->SpmiLock);
        wr(g, GCC_VOTE, rd(g, GCC_VOTE) & ~VOTE_BLSP2_AHB);
        KeReleaseSpinLock(&u->SpmiLock, irql);
    }
}

static BOOLEAN qup_wait(volatile ULONG *q, ULONG reg, ULONG mask, ULONG want) {
    for (ULONG i = 0U; i < 1000U; ++i) {
        if ((rd(q, reg) & mask) == want) return 1;
        KeStallExecutionProcessor(10U);
    }
    return 0;
}
static BOOLEAN qup_state(volatile ULONG *q, ULONG s) {
    if (!qup_wait(q, QUP_STATE, QUP_VALID, QUP_VALID)) return 0;
    wr(q, QUP_STATE, s);
    return qup_wait(q, QUP_STATE, QUP_VALID | 3U, QUP_VALID | s);
}
static BOOLEAN qup_begin(volatile ULONG *q, ULONG count_reg, ULONG count) {
    if (!qup_state(q, 0U)) return 0;
    wr(q, QUP_IO_MODE, QUP_PACK);
    wr(q, count_reg, count);
    return qup_state(q, QUP_RUN) && qup_state(q, QUP_PAUSE);
}
static BOOLEAN qup_reset(volatile ULONG *q) {
    wr(q, QUP_SW_RESET, 1U);
    if (!qup_wait(q, QUP_STATE, QUP_VALID, QUP_VALID)) return 0;
    wr(q, QUP_CONFIG, 0x20FU);                          /* I2C, 16-bit words */
    wr(q, QUP_IO_MODE, QUP_PACK);
    wr(q, QUP_OPERATIONAL_MASK, 0U);
    wr(q, QUP_ERROR_EN, 0U);
    wr(q, QUP_I2C_MASTER, 0U);
    wr(q, QUP_I2C_CLOCK, I2C_100KHZ);
    return 1;
}

/* Sends the register number and, if value is not negative, one byte. */
static BOOLEAN i2c_send(volatile ULONG *q, ULONG reg, LONG value) {
    ULONG first = TAG_START | (FUSB_ADDRESS << 1);
    if (!qup_begin(q, QUP_WRITE_COUNT, value < 0 ? 2U : 3U)) return 0;
    wr(q, QUP_OUT_FIFO, first | (((value < 0 ? TAG_STOP : TAG_DATA) | reg) << 16));
    if (value >= 0) wr(q, QUP_OUT_FIFO, TAG_STOP | (ULONG)value);
    if (!qup_state(q, QUP_RUN) || !qup_wait(q, QUP_OPERATIONAL, OUT_BUSY, 0U)) return 0;
    KeStallExecutionProcessor(300U);                    /* the last byte is still on the wire */
    return !(rd(q, QUP_I2C_STATUS) & I2C_ERRORS);
}

static BOOLEAN i2c_receive(volatile ULONG *q, UCHAR *value) {
    if (!qup_begin(q, QUP_READ_COUNT, 1U)) return 0;
    wr(q, QUP_OUT_FIFO, TAG_START | (FUSB_ADDRESS << 1) | 1U | ((TAG_READ | 1U) << 16));
    if (!qup_state(q, QUP_RUN)) return 0;
    for (ULONG i = 0U; i < 1000U; ++i) {
        if (rd(q, QUP_I2C_STATUS) & I2C_ERRORS) return 0;
        if (rd(q, QUP_OPERATIONAL) & IN_READY) {
            *value = (UCHAR)rd(q, QUP_IN_FIFO);
            KeStallExecutionProcessor(100U);
            return 1;
        }
        KeStallExecutionProcessor(10U);
    }
    return 0;
}

/* One visit to the chip: writes MODES if asked to, then reads the registers in the list. */
static BOOLEAN chip(USBC *u, LONG modes, const UCHAR *regs, UCHAR *values, ULONG count) {
    BOOLEAN voted, ok = 0;
    if (!u->Gcc || !u->Pins || !u->Qup) return 0;
    for (ULONG pin = 0U; pin < 0x2000U; pin += 0x1000U)
        if ((rd(u->Pins, pin) & PIN_MASK) != (PIN_I2C7 & PIN_MASK)) wr(u->Pins, pin, PIN_I2C7);
    for (ULONG attempt = 0U; attempt < 3U && !ok; ++attempt) {
        if (clocks_on(u, &voted) && qup_reset(u->Qup)) {
            ok = modes < 0 || i2c_send(u->Qup, FUSB_MODES, modes);
            for (ULONG i = 0U; ok && i < count; ++i) ok = i2c_send(u->Qup, regs[i], -1) && i2c_receive(u->Qup, &values[i]);
            qup_state(u->Qup, 0U);
        }
        clocks_off(u, voted);
    }
    return ok;
}

static BOOLEAN chip_setup(USBC *u) {
    static const UCHAR regs[2] = { FUSB_ID, FUSB_MODES };
    UCHAR v[2] = { 0U, 0U };
    if (!chip(u, -1, regs, v, 2U)) { event(u, EV_CHIP_FAIL, 0U); return 0; }
    event(u, EV_CHIP, ((ULONG)v[0] << 8) | v[1]);
    if ((v[0] & 0xF0U) != 0x10U) return 0;
    if (v[1] == MODES_DUAL) return 1;
    if (!chip(u, (LONG)MODES_DUAL, &regs[1], v, 1U) || v[0] != MODES_DUAL) { event(u, EV_CHIP_FAIL, 0x100U | v[0]); return 0; }
    return 1;
}

/* ---- Port state ---- */
enum { CABLE_NONE, CABLE_ACCESSORY, CABLE_UNKNOWN };

static ULONG chip_cable(USBC *u) {
    static const UCHAR regs[2] = { FUSB_STATUS, FUSB_TYPE };
    UCHAR v[2];
    u->ChipAsked = 1U;
    if (!chip(u, -1, regs, v, 2U)) return CABLE_UNKNOWN;
    USHORT state = (USHORT)(((ULONG)v[0] << 8) | v[1]);
    if (state != u->State) {
        u->State = state;
        event(u, EV_STATE, state);
    }
    return ((v[0] & STATUS_ATTACH) && v[1] == TYPE_ACCESSORY) ? CABLE_ACCESSORY : CABLE_NONE;
}

/* The ID line costs one register read, the chip a whole I2C exchange with clocks. While the line is high
 * nothing else has to be asked. As a host both have to agree that something is attached. */
static ULONG cable(USBC *u) {
    UCHAR id;
    if (!u->ChipReady) return CABLE_UNKNOWN;
    if (u->IdLine) {
        if (!pm_read(u, P_ID, REG_RT_STATUS, &id)) return CABLE_UNKNOWN;
        if (id & 1U) return CABLE_NONE;
        if (u->Host && ++u->ChipLooks < CHIP_LOOKS) return CABLE_ACCESSORY;
    }
    ULONG c = chip_cable(u);
    if (c == CABLE_ACCESSORY) u->ChipLooks = 0U;        /* otherwise the second look asks the chip too */
    return c;
}

static BOOLEAN port_is_dead(USBC *u) {                  /* no voltage from outside */
    UCHAR rt, in;
    return pm_read(u, P_USB, REG_RT_STATUS, &rt) && pm_read(u, P_USB, USB_INPUT, &in)
        && !(rt & USB_PRESENT) && !(in & USB_INPUT_RANGE);
}

/* ---- 5 V ---- */
/* Never sleeps: also called for a system power request. */
static BOOLEAN boost_off(USBC *u) {
    if (!u->PmicReady) return 1;
    BOOLEAN ok = pm_change(u, P_BATIF, BATIF_CMD_CHG, CMD_OTG, 0U);
    pm_change(u, P_OTG, OTG_TRIM, TRIM_NO_PULSE_SKIP, 0U);
    if (ok) u->Boost = 0U;
    return ok;
}

static BOOLEAN boost_on(USBC *u) {
    UCHAR cfg = 0U, icfg = 0U;
    if (u->Asleep || !port_is_dead(u)) { event(u, EV_BOOST_REFUSED, u->Asleep); return 0; }
    pm_read(u, P_OTG, OTG_CFG, &cfg);
    pm_read(u, P_OTG, OTG_ICFG, &icfg);
    event(u, EV_CONFIG, ((ULONG)cfg << 8) | icfg);
    if (!pm_change(u, P_OTG, OTG_CFG, OTG_CFG_MASK, OTG_CFG_BY_COMMAND)
        || !pm_change(u, P_OTG, OTG_ICFG, OTG_ICFG_LIMIT, OTG_ICFG_LIMIT)
        || !pm_change(u, P_OTG, OTG_TRIM, TRIM_NO_PULSE_SKIP, TRIM_NO_PULSE_SKIP)) {
        event(u, EV_BOOST_FAIL, 1U);
        boost_off(u);
        return 0;
    }
    sleep(BOOST_SOFT_START);
    if (!port_is_dead(u)) { event(u, EV_BOOST_REFUSED, 2U); boost_off(u); return 0; }
    u->Boost = 1U;
    __asm__ volatile("dmb ish" ::: "memory");
    BOOLEAN ok = !u->Asleep && pm_change(u, P_BATIF, BATIF_CMD_CHG, CMD_OTG, CMD_OTG);
    __asm__ volatile("dmb ish" ::: "memory");
    if (!ok || u->Asleep) {                             /* a power request may have come in between */
        event(u, EV_BOOST_FAIL, 2U);
        boost_off(u);
        return 0;
    }
    event(u, EV_BOOST_ON, 0U);
    return 1;
}

/* ---- USB role ---- */
static NTSTATUS role_call(ULONG code, ULONG *value) {
    WCHAR *list = 0;
    NTSTATUS st = IoGetDeviceInterfaces(&g_role_switch, 0, 0U, &list);
    if (!NT_SUCCESS(st)) return st;
    if (!list) return STATUS_NO_SUCH_DEVICE;
    st = STATUS_NO_SUCH_DEVICE;
    if (list[0]) {
        UNICODE_STRING name;
        OBJECT_ATTRIBUTES oa = { sizeof(oa), 0, &name, 0x240U, 0, 0 };
        IO_STATUS_BLOCK io = { 0, 0U };
        HANDLE f = 0;
        RtlInitUnicodeString(&name, list);
        st = ZwCreateFile(&f, 0x100003U, &oa, &io, 0, 0U, 3U, 1U, 0x20U, 0, 0U);   /* synchronous */
        if (NT_SUCCESS(st)) {
            BOOLEAN set = code == IOCTL_ROLE_SET;
            st = ZwDeviceIoControlFile(f, 0, 0, 0, &io, code, set ? value : 0, set ? 4U : 0U, set ? 0 : value, set ? 0U : 4U);
            ZwClose(f);
        }
    }
    ExFreePoolWithTag(list, 0U);
    return st;
}

/* Windows saves the role it was given. After a crash with an accessory attached the phone would start as a
 * host and no PC could see it, so the saved value is removed at once. */
static BOOLEAN role_ask(USBC *u, ULONG role) {
    ULONG v = role;
    event(u, EV_ROLE_ASKED, role);
    log_save(u);                                        /* saved first: Windows may take long to answer */
    NTSTATUS st = role_call(IOCTL_ROLE_SET, &v);
    HANDLE k = key_open(KEY_ROLE, 0);
    if (k) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, L"RoleSwitchMode");
        if (NT_SUCCESS(ZwDeleteValueKey(k, &name))) ZwFlushKey(k);
        ZwClose(k);
    }
    if (NT_SUCCESS(st)) event(u, EV_ROLE, role);
    else event(u, EV_ROLE_FAIL, (ULONG)st);
    return NT_SUCCESS(st);
}

/* The clocks Windows switches on and off for each role (gcc-msm8996): system and memory bus, controller,
 * its timer, PHY auxiliary, PHY registers. */
static const ULONG g_usb_clocks[] = { 0x0F03CU, 0x83018U, GCC_USB_MASTER, 0x0F010U, 0x50000U, 0x6A004U };

static BOOLEAN usb_powered(USBC *u) {
    return (rd(u->Gcc, GCC_USB_POWER) & (POWER_IS_ON | POWER_COLLAPSE)) == POWER_IS_ON
        && !(rd(u->Gcc, GCC_USB_MASTER) & 0x80000000U);
}

static BOOLEAN usb_power_on(USBC *u) {
    volatile ULONG *g = u->Gcc;
    wr(g, GCC_USB_POWER, rd(g, GCC_USB_POWER) & ~POWER_COLLAPSE);
    for (ULONG i = 0U; i < 1000U && !(rd(g, GCC_USB_POWER) & POWER_IS_ON); ++i) KeStallExecutionProcessor(1U);
    if (!(rd(g, GCC_USB_POWER) & POWER_IS_ON)) return 0;
    for (ULONG c = 0U; c < sizeof(g_usb_clocks) / sizeof(g_usb_clocks[0]); ++c) {
        wr(g, g_usb_clocks[c], rd(g, g_usb_clocks[c]) | 1U);
        for (ULONG i = 0U; i < 500U && (rd(g, g_usb_clocks[c]) & 0x80000000U); ++i) KeStallExecutionProcessor(1U);
    }
    return usb_powered(u);
}

static void usb_power_off(USBC *u) {                    /* only if no role came up that would do it */
    for (ULONG c = sizeof(g_usb_clocks) / sizeof(g_usb_clocks[0]); c--; )
        wr(u->Gcc, g_usb_clocks[c], rd(u->Gcc, g_usb_clocks[c]) & ~1U);
    wr(u->Gcc, GCC_USB_POWER, rd(u->Gcc, GCC_USB_POWER) | POWER_COLLAPSE);
}

static BOOLEAN role_set(USBC *u, ULONG role) {
    if (!u->Gcc) return 0;
    if (!role_ask(u, ROLE_NONE)) return 0;
    sleep(OLD_ROLE_MIN);
    ULONG quiet = 0U, looks = 0U;
    for (; looks < OLD_ROLE_LOOKS && quiet < OLD_ROLE_QUIET; ++looks) {     /* its power is taken away late */
        quiet = usb_powered(u) ? 0U : quiet + 1U;
        sleep(LOOK);
    }
    BOOLEAN on = usb_power_on(u);
    event(u, EV_POWER, ((ULONG)on << 8) | looks);
    if (!on) return 0;                                  /* without power the new role would freeze the phone */
    if (role_ask(u, role)) return 1;
    usb_power_off(u);
    return 0;
}

/* ---- The device role came up dead ---- */
/* Everything that tells a dead start from a good one, for the registry. Only with power: checked and read without
 * a pause in between, as reading a block that has just lost its power freezes the phone. */
static BOOLEAN device_look(USBC *u, ULONG v[8]) {
    ULONG irql = KeAcquireSpinLockRaiseToDpc(&u->SpmiLock);
    BOOLEAN on = usb_powered(u);
    if (on) {
        v[0] = rd(u->Device, DWC_CONFIG);
        v[1] = rd(u->Device, DWC_CONTROL);
        v[2] = rd(u->Device, DWC_STATUS);
        v[3] = rd(u->Device, DWC_GCTL);
        v[4] = rd(u->Device, DWC_PHY);
        v[5] = rd(u->Wrapper, WRAPPER_PHY);
    }
    KeReleaseSpinLock(&u->SpmiLock, irql);
    v[6] = rd(u->Gcc, GCC_USB_POWER);
    v[7] = (ULONG)(KeQueryInterruptTime() >> 13);
    return on;
}

static void restart_begin(USBC *u) {
    u->Tried = 1U;
    u->Restarts++;
    mark(u, 1U);
    if (!role_ask(u, ROLE_NONE)) { mark(u, 0U); return; }
    u->NoRole = 1U;
    u->Quiet = u->Looks = 0U;
    sleep(OLD_ROLE_MIN);
}

/* Called at every poll until the device role is back. As long as the old one keeps its power nothing is asked:
 * no USB until the next start is better than a frozen phone. */
static void restart_go_on(USBC *u) {
    if (u->Looks < RESTART_LOOKS) u->Looks++;
    u->Quiet = usb_powered(u) ? 0U : u->Quiet + 1U;
    if (u->Quiet < OLD_ROLE_QUIET) return;
    u->Quiet = 0U;
    BOOLEAN on = usb_power_on(u);
    event(u, EV_POWER, ((ULONG)on << 8) | (u->Looks > 255U ? 255U : u->Looks));
    if (!on) return;
    /* The role must not start before op3touch.sys has told the controller about the cable. */
    ULONG n = 0U;
    while (n < CABLE_LOOKS && usb_powered(u) && !(rd(u->Wrapper, WRAPPER_PHY) & CABLE_IS_IN)) { sleep(LOOK); n++; }
    if (u->Asleep || !usb_powered(u)) return;
    if (!role_ask(u, ROLE_DEFAULT)) { usb_power_off(u); return; }
    u->NoRole = 0U;
    u->Silent = 0U;
    mark(u, 0U);
    event(u, EV_RESTARTED, n);
}

static void watch_pc(USBC *u) {
    ULONG v[8] = { 0U };
    if (!u->Device || !u->Wrapper || !u->Gcc || u->Asleep || KeQueryInterruptTime() < (ULONGLONG)SETTLED) return;
    /* With a working ID line the chip was not asked: only if there is voltage on the port. */
    if (!u->ChipAsked && (port_is_dead(u) ? u->State != 0U : !u->Linked && !u->Tried)) chip_cable(u);
    if ((u->State & 0x1FFU) != ((STATUS_ATTACH << 8) | TYPE_PC)) {
        u->Silent = 0U;
        u->Linked = u->Tried = 0U;
        return;
    }
    if (u->Linked) return;
    if (!device_look(u, v)) { u->Silent = 0U; return; }     /* asleep, as with a charger */
    if (v[0] & PC_ADDRESS) {
        u->Linked = 1U;
        event(u, EV_LINKED, v[0] & PC_ADDRESS);
        value_save(L"RegistersLinked", 3U, v, sizeof(v));
        return;
    }
    if (u->Tried || ++u->Silent < SILENT_LOOKS) return;
    u->Silent = 0U;
    event(u, EV_SILENT, v[2] >> 16);
    value_save(L"RegistersSilent", 3U, v, sizeof(v));
    if (u->RestartOff || u->Restarts >= MAX_RESTARTS) { u->Tried = 1U; return; }
    restart_begin(u);
}

/* ---- Accessory comes and goes ---- */
static void detach(USBC *u);

static void attach(USBC *u) {
    if (!port_is_dead(u)) { event(u, EV_BOOST_REFUSED, 3U); return; }    /* asked again at the next poll */
    event(u, EV_ATTACH, 0U);
    u->Faults = 0U;
    u->Lost = 0U;
    u->Latched = 0U;
    u->Host = 1U;                                       /* from here on the way back is needed, whatever happens */
    if (!role_set(u, ROLE_HOST)) {
        u->Ignore = 1U;
        detach(u);
        return;
    }
    u->Empty = 0U;
    u->EmptyLimit = EMPTY_LOOKS;
    if (cable(u) != CABLE_ACCESSORY) return;            /* pulled in the meantime? the next poll decides */
    if (!boost_on(u)) u->Latched = 1U;
    else sleep(BOOST_SETTLE);
}

static void detach(USBC *u) {
    if (u->Boost) {
        BOOLEAN ok = boost_off(u);
        event(u, EV_BOOST_OFF, ok);
        if (!ok) return;                                /* tried again at the next poll */
        sleep(BOOST_DISCHARGE);
    }
    if (u->Host && !role_set(u, ROLE_DEFAULT) && ++u->BackTries < MAX_BACK_TRIES) return;
    u->BackTries = 0U;
    u->Host = 0U;
    u->Latched = 0U;
    event(u, EV_DETACH, 0U);
}

static void watch_boost(USBC *u) {
    UCHAR rt = 0U;
    if (u->Latched) return;
    if (!u->Boost) {
        if (!boost_on(u)) u->Latched = 1U;
        return;
    }
    if (pm_read(u, P_USB, REG_RT_STATUS, &rt) && !(rt & (OTG_FAULT | USB_PRESENT))) {
        if (u->Faults && KeQueryInterruptTime() - u->LastFault > (ULONGLONG)FAULT_MEMORY) u->Faults = 0U;
        return;
    }
    boost_off(u);
    u->LastFault = KeQueryInterruptTime();
    event(u, EV_FAULT, ((ULONG)u->Faults << 8) | rt);
    if (++u->Faults >= MAX_FAULTS) {                    /* the inrush of a drive may need a second try */
        u->Latched = 1U;
        event(u, EV_LATCHED, 0U);
        return;
    }
    sleep(100 * MS);
    if (!boost_on(u)) u->Latched = 1U;
    else sleep(BOOST_SETTLE);
}

/* The controller sees whether a device is plugged into the port. Read only while Windows runs it as a host. */
static BOOLEAN port_empty(USBC *u) {
    if (!u->Xhci || !u->Gcc || u->Asleep || !usb_powered(u)) return 0;
    ULONG port = (rd(u->Xhci, 0U) & 0xFFU) + XHCI_PORT;
    return !((rd(u->Xhci, port) | rd(u->Xhci, port + 0x10U)) & PORT_CONNECTED);
}

/* Nothing on the port for a while, but the chip still reports an accessory. That is an empty adapter, or the
 * chip did not notice the unplugging. 5 V go off, the chip starts over and is asked again. */
static void probe(USBC *u) {
    static const UCHAR regs[1] = { FUSB_MODES };
    UCHAR v = 0U;
    u->Empty = 0U;
    u->EmptyLimit = EMPTY_LOOKS_LATER;
    if (!boost_off(u)) return;
    sleep(BOOST_DISCHARGE + LOOK);
    BOOLEAN dead = port_is_dead(u);
    BOOLEAN ok = chip(u, (LONG)MODES_SINK, regs, &v, 1U);
    sleep(LOOK);
    ok = chip(u, (LONG)MODES_DUAL, regs, &v, 1U) && ok;
    sleep(4 * LOOK);
    ULONG c = chip_cable(u);
    event(u, EV_PROBE, ((ULONG)dead << 8) | ((ULONG)ok << 4) | c);
    if (!dead || c != CABLE_ACCESSORY) detach(u);
    else if (!u->Latched && !boost_on(u)) u->Latched = 1U;
}

static void poll(USBC *u) {
    u->ChipAsked = 0U;
    if (u->NoRole) {                                    /* accessories have to wait, too */
        restart_go_on(u);
        return;
    }
    if (!u->RoleKnown) {                                /* the role switch may start after this driver */
        ULONG role = 0U;
        if (!NT_SUCCESS(role_call(IOCTL_ROLE_CURRENT, &role))) {
            if (++u->RoleTries < MAX_ROLE_TRIES) return;
            event(u, EV_ROLE_FAIL, 0U);
        }
        u->RoleKnown = 1U;
        event(u, EV_ROLE, 0x100U | role);
        if (role == ROLE_HOST) u->Host = 1U;            /* left over: goes back below unless something is attached */
        if (u->Host && cable(u) != CABLE_ACCESSORY) detach(u);
        else if (u->Host && !boost_on(u)) u->Latched = 1U;
        return;
    }
    ULONG c = cable(u);
    if (c == CABLE_UNKNOWN) {
        if (u->Host && ++u->Lost >= MAX_LOST) detach(u);
        return;
    }
    u->Lost = 0U;
    if (c == CABLE_NONE) u->Ignore = 0U;
    else if (u->Ignore) return;
    if ((c == CABLE_ACCESSORY) != (u->Host != 0U)) {
        sleep(DEBOUNCE);
        if (cable(u) != c) return;
        if (c == CABLE_ACCESSORY) attach(u);
        else detach(u);
    } else if (u->Host) {
        watch_boost(u);
        u->Empty = port_empty(u) ? u->Empty + 1U : 0U;
        if (u->Empty >= u->EmptyLimit) probe(u);
        else if (!port_empty(u)) u->EmptyLimit = EMPTY_LOOKS;
    } else if (c == CABLE_NONE) {
        watch_pc(u);
    }
}

static void worker(PVOID context) {
    USBC *u = context;
    PVOID objects[2] = { &u->Stop, &u->Display };
    UCHAR v[2] = { 0U, 0U };

    event(u, EV_START, 1U);
    u->RestartOff = mark_left();
    if (u->RestartOff) event(u, EV_RESTART_OFF, 0U);
    u->PmicReady = pmic_setup(u);
    if (!u->PmicReady) event(u, EV_PMIC_FAIL, 0U);
    if (u->PmicReady) {
        if (pm_read(u, P_BATIF, BATIF_CMD_CHG, &v[0]) && (v[0] & CMD_OTG)) {
            event(u, EV_LEFTOVER, v[0]);
            boost_off(u);
        }
        u->ChipReady = chip_setup(u);
        /* Use the ID line only if it is set up as a digital input. */
        if (pm_read(u, P_ID, GPIO_MODE, &v[0]) && pm_read(u, P_ID, GPIO_ENABLE, &v[1])) {
            u->IdLine = !(v[0] & 0x70U) && (v[1] & 0x80U);
            event(u, EV_GPIO, ((ULONG)v[0] << 8) | v[1]);
        }
    }
    log_save(u);
    for (;;) {
        LONGLONG t = u->Host || (u->NoRole && u->Looks < RESTART_LOOKS) ? -(LONGLONG)POLL_HOST : -(LONGLONG)POLL_IDLE;
        /* Nothing attached and the display off: no timer, so that the phone can sleep. */
        BOOLEAN rest = !u->Host && !u->NoRole && u->RoleKnown && (!u->DisplayOn || !u->ChipReady);
        NTSTATUS st = KeWaitForMultipleObjects(2U, objects, 1U, 0U, 0U, 0U, rest ? 0 : &t, 0);
        if (st == STATUS_SUCCESS) break;
        if (u->Asleep) {
            if (u->Boost) boost_off(u);
            if (u->Marked) mark(u, 0U);                 /* switched off in between is not frozen */
            continue;
        }
        if (u->ChipReady || !u->RoleKnown || u->Host) poll(u);
        log_save(u);
    }
    if (u->Host || u->Boost) detach(u);
    if (u->Marked) mark(u, 0U);
    event(u, EV_STOP, u->Host);
    log_save(u);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS display_changed(const GUID *setting, PVOID value, ULONG size, PVOID context) {
    USBC *u = context;
    (void)setting;
    if (value && size >= 4U) {
        u->DisplayOn = *(ULONG *)value != 0U;
        KeSetEvent(&u->Display, 0U, 0U);
    }
    return STATUS_SUCCESS;
}

/* ---- Start and stop ---- */
static void unmap(volatile ULONG **p, ULONG size) {
    if (*p) MmUnmapIoSpace((PVOID)*p, size);
    *p = 0;
}

static void stop(USBC *u) {
    if (u->DisplayCallback) PoUnregisterPowerSettingCallback(u->DisplayCallback);
    u->DisplayCallback = 0;
    if (u->Thread) {
        KeSetEvent(&u->Stop, 0U, 0U);
        KeWaitForSingleObject(u->Thread, 0U, 0U, 0U, 0);
        ObfDereferenceObject(u->Thread);
        u->Thread = 0;
    }
    if (u->Boost) boost_off(u);
    u->PmicReady = 0U;
    for (ULONG p = 0U; p < P_COUNT; ++p) {
        unmap(&u->Read[p], PAGE);
        unmap(&u->Write[p], PAGE);
    }
    unmap(&u->Gcc, GCC_SIZE);
    unmap(&u->Pins, 2U * PAGE);
    unmap(&u->Qup, PAGE);
    unmap(&u->Xhci, PAGE);
    unmap(&u->Device, PAGE);
    unmap(&u->Wrapper, PAGE);
    u->Started = 0U;
}

static NTSTATUS start(USBC *u) {
    if (u->Started) return STATUS_SUCCESS;
    HANDLE thread = 0;
    u->Host = u->RoleKnown = u->Latched = u->Ignore = u->ChipReady = u->IdLine = u->RoleTries = u->BackTries = u->ChipLooks = 0U;
    u->Linked = u->Tried = u->Restarts = u->NoRole = u->Marked = u->RestartOff = 0U;
    u->Silent = u->Quiet = u->Looks = 0U;
    u->Asleep = 0U;
    u->Empty = 0U;
    u->EmptyLimit = EMPTY_LOOKS;
    u->DisplayOn = 1U;
    KeInitializeEvent(&u->Stop, 0U, 0U);
    KeInitializeEvent(&u->Display, 1U, 0U);
    u->Gcc  = MmMapIoSpaceEx(GCC_BASE, GCC_SIZE, MAP_RW);
    u->Pins = MmMapIoSpaceEx(TLMM_GPIO55, 2U * PAGE, MAP_RW);
    u->Qup  = MmMapIoSpaceEx(QUP1_BASE, PAGE, MAP_RW);
    u->Xhci = MmMapIoSpaceEx(XHCI_BASE, PAGE, MAP_RO);
    u->Device  = MmMapIoSpaceEx(DEVICE_BASE, PAGE, MAP_RO);
    u->Wrapper = MmMapIoSpaceEx(WRAPPER_BASE, PAGE, MAP_RO);
    u->Started = 1U;
    NTSTATUS st = PsCreateSystemThread(&thread, 0x1FFFFFU, 0, 0, 0, worker, u);
    if (!NT_SUCCESS(st)) { stop(u); return st; }
    /* The handle is a kernel handle of this process; the reference below always succeeds for it. */
    ObReferenceObjectByHandle(thread, 0x100000U, 0, 0U, &u->Thread, 0);
    ZwClose(thread);
    PoRegisterPowerSettingCallback(u->Self, &g_display, display_changed, u, &u->DisplayCallback);
    return STATUS_SUCCESS;
}

/* ---- Requests ---- */
static NTSTATUS pass(USBC *u, IRP *irp) {
    irp->Stack++;
    irp->CurrentLocation++;
    return IofCallDriver(u->Lower, irp);
}

static NTSTATUS finish(IRP *irp, NTSTATUS st) {
    irp->IoStatus.Status = st;
    IofCompleteRequest(irp, 0);
    return st;
}

static NTSTATUS on_lower_done(DEVICE_OBJECT *device, IRP *irp, PVOID context) {
    (void)device;
    (void)irp;
    KeSetEvent(context, 0U, 0U);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS pass_and_wait(USBC *u, IRP *irp) {
    KEVENT done;
    IO_STACK_LOCATION *now = irp->Stack, *next = now - 1;
    KeInitializeEvent(&done, 0U, 0U);
    *next = *now;
    next->Completion = on_lower_done;
    next->Context = &done;
    next->Control = 0xE0U;                              /* on success, error and cancel */
    NTSTATUS st = IofCallDriver(u->Lower, irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&done, 0U, 0U, 0U, 0);
        st = irp->IoStatus.Status;
    }
    return st;
}

static NTSTATUS on_pnp(DEVICE_OBJECT *device, IRP *irp) {
    USBC *u = device->DeviceExtension;
    NTSTATUS st;
    switch (irp->Stack->MinorFunction) {
    case IRP_MN_START_DEVICE:
        st = pass_and_wait(u, irp);
        return finish(irp, NT_SUCCESS(st) ? start(u) : st);
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
        stop(u);
        /* fall through */
    case IRP_MN_QUERY_REMOVE:
    case IRP_MN_CANCEL_REMOVE:
    case IRP_MN_QUERY_STOP:
    case IRP_MN_CANCEL_STOP:
        irp->IoStatus.Status = STATUS_SUCCESS;
        return pass(u, irp);
    case IRP_MN_REMOVE_DEVICE:
        stop(u);
        irp->IoStatus.Status = STATUS_SUCCESS;
        st = pass(u, irp);
        IoDetachDevice(u->Lower);
        IoDeleteDevice(device);
        return st;
    default:
        return pass(u, irp);
    }
}

static NTSTATUS on_power(DEVICE_OBJECT *device, IRP *irp) {
    USBC *u = device->DeviceExtension;
    IO_STACK_LOCATION *s = irp->Stack;
    if (s->MinorFunction == IRP_MN_SET_POWER && s->Power.Type == SYSTEM_POWER_STATE) {
        u->Asleep = s->Power.State != POWER_SYSTEM_WORKING;
        __asm__ volatile("dmb ish" ::: "memory");
        if (u->Asleep && u->Boost) boost_off(u);
    }
    PoStartNextPowerIrp(irp);
    irp->Stack++;
    irp->CurrentLocation++;
    return PoCallDriver(u->Lower, irp);
}

static NTSTATUS on_other(DEVICE_OBJECT *device, IRP *irp) {
    return pass(device->DeviceExtension, irp);
}

static NTSTATUS on_open(DEVICE_OBJECT *device, IRP *irp) {
    (void)device;
    irp->IoStatus.Information = 0U;
    return finish(irp, STATUS_SUCCESS);
}

static NTSTATUS add_device(DRIVER_OBJECT *driver, DEVICE_OBJECT *pdo) {
    DEVICE_OBJECT *device = 0;
    NTSTATUS st = IoCreateDevice(driver, sizeof(USBC), 0, 0x22U, 0x100U, 0, &device);
    if (!NT_SUCCESS(st)) return st;
    USBC *u = device->DeviceExtension;
    clear(u, sizeof(*u));
    u->Self = device;
    KeInitializeSpinLock(&u->SpmiLock);
    u->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!u->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    device->Flags = (device->Flags | 0x4U) & ~0x80U;    /* buffered I/O; ready */
    return STATUS_SUCCESS;
}

static void unload(DRIVER_OBJECT *driver) { (void)driver; }

NTSTATUS DriverEntry(DRIVER_OBJECT *driver, UNICODE_STRING *path) {
    (void)path;
    driver->DriverUnload = unload;
    driver->DriverExtension->AddDevice = add_device;
    driver->MajorFunction[IRP_MJ_CREATE] = on_open;
    driver->MajorFunction[IRP_MJ_CLOSE] = on_open;
    driver->MajorFunction[IRP_MJ_CLEANUP] = on_open;
    driver->MajorFunction[IRP_MJ_PNP] = on_pnp;
    driver->MajorFunction[IRP_MJ_POWER] = on_power;
    driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = on_other;
    return STATUS_SUCCESS;
}
