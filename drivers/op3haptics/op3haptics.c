/*
 * op3haptics.sys - vibration motor driver for the OnePlus 3 on Windows 10 Mobile (ARM32, WDM).
 *
 * Takes the place of Qualcomm's qchwnhaptics8996.sys and mshwnclx.sys on ACPI\QCOM24A4 and speaks the
 * same interface to Windows: ring tones, alarms, notifications, fingerprint feedback.
 *
 * Hardware: PMI8996 haptics block (SPMI slave 3, 0xC000) with a brushed motor (ERM). The values below are
 * those of the phone's own Android device tree. Registers are reached through qcspmi8996.sys.
 *
 * Windows asks for pulses as short as 40 ms (fingerprint), made for the linear actuator of the HP Elite x3.
 * The motor of this phone hardly starts to turn in that time, so no pulse is shorter than HAP_MIN_PULSE.
 *
 * Power: this driver owns the power policy of the device. The device is in D0 only while the motor runs and
 * in D3 at all other times, also when Windows shuts down.
 */
#include <stdint.h>

typedef int32_t  NTSTATUS;
typedef uint8_t  UCHAR, BOOLEAN;
typedef uint16_t USHORT, WCHAR;
typedef uint32_t ULONG;
typedef int32_t  LONG;
typedef int64_t  LONGLONG;
typedef uint64_t ULONGLONG;
typedef void    *PVOID, *HANDLE;

#define NT_SUCCESS(s)                    ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS                   ((NTSTATUS)0)
#define STATUS_TIMEOUT                   ((NTSTATUS)0x00000102)
#define STATUS_PENDING                   ((NTSTATUS)0x00000103)
#define STATUS_INVALID_PARAMETER         ((NTSTATUS)0xC000000D)
#define STATUS_NO_SUCH_DEVICE            ((NTSTATUS)0xC000000E)
#define STATUS_INVALID_DEVICE_REQUEST    ((NTSTATUS)0xC0000010)
#define STATUS_MORE_PROCESSING_REQUIRED  ((NTSTATUS)0xC0000016)
#define STATUS_BUFFER_TOO_SMALL          ((NTSTATUS)0xC0000023)
#define STATUS_INSUFFICIENT_RESOURCES    ((NTSTATUS)0xC000009A)
#define STATUS_DEVICE_NOT_READY          ((NTSTATUS)0xC00000A3)
#define STATUS_DEVICE_HARDWARE_ERROR     ((NTSTATUS)0xC0000483)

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

#pragma pack(push, 4)
typedef struct {
    UCHAR  Type, ShareDisposition;
    USHORT Flags;
    UCHAR  Class, ConnectionType, Reserved[2];
    ULONG  IdLow, IdHigh;
} RESOURCE;                                             /* CM_PARTIAL_RESOURCE_DESCRIPTOR, connection */
typedef struct {
    ULONG    ListCount, InterfaceType, BusNumber;
    USHORT   Version, Revision;
    ULONG    Count;
    RESOURCE Item[1];
} RESOURCE_LIST;                                        /* CM_RESOURCE_LIST with one full descriptor */
#pragma pack(pop)

typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction, MinorFunction, Flags, Control;
    ULONG Pad;
    union {
        struct { ULONG OutputLength, InputLength, Code; PVOID Type3; } Ioctl;
        struct { PVOID Raw; RESOURCE_LIST *Translated; } Start;
        struct { ULONG Context, Type, State, Action; } Power;
    } u;                                                /* +0x08 */
    DEVICE_OBJECT *DeviceObject;                        /* +0x18 */
    PVOID          FileObject;
    COMPLETION     Completion;
    PVOID          Context;
} IO_STACK_LOCATION;

typedef struct _IRP {
    UCHAR              Pad0[0x0C];
    PVOID              SystemBuffer;                    /* +0x0C */
    UCHAR              Pad1[8];
    IO_STATUS_BLOCK    IoStatus;                        /* +0x18 */
    UCHAR              RequestorMode;
    BOOLEAN            PendingReturned;
    char               StackCount, CurrentLocation;     /* +0x23 */
    UCHAR              Pad2[0x3C];
    IO_STACK_LOCATION *Stack;                           /* +0x60 */
} IRP;

_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28 && sizeof(RESOURCE) == 0x10, "ARM32 layout");
_Static_assert(__builtin_offsetof(DRIVER_OBJECT, DriverUnload) == 0x34, "ARM32 layout");
_Static_assert(__builtin_offsetof(DEVICE_OBJECT, DeviceExtension) == 0x28, "ARM32 layout");
_Static_assert(__builtin_offsetof(IRP, IoStatus) == 0x18 && __builtin_offsetof(IRP, Stack) == 0x60, "ARM32 layout");
_Static_assert(__builtin_offsetof(RESOURCE_LIST, Item) == 0x14, "ARM32 layout");

#define IRP_MJ_CREATE            0x00
#define IRP_MJ_CLOSE             0x02
#define IRP_MJ_DEVICE_CONTROL    0x0E
#define IRP_MJ_CLEANUP           0x12
#define IRP_MJ_POWER             0x16
#define IRP_MJ_PNP               0x1B
#define IRP_MN_START_DEVICE      0x00
#define IRP_MN_REMOVE_DEVICE     0x02
#define IRP_MN_STOP_DEVICE       0x04
#define IRP_MN_SURPRISE_REMOVAL  0x17
#define IRP_MN_SET_POWER         0x02
#define SYSTEM_POWER_STATE       0U
#define DEVICE_POWER_STATE       1U
#define POWER_SYSTEM_WORKING     1U
#define POWER_DEVICE_D0          1U
#define POWER_DEVICE_D3          4U

#define IMPORT __declspec(dllimport)
IMPORT NTSTATUS IoCreateDevice(DRIVER_OBJECT *, ULONG, UNICODE_STRING *, ULONG, ULONG, BOOLEAN, DEVICE_OBJECT **);
IMPORT DEVICE_OBJECT *IoAttachDeviceToDeviceStack(DEVICE_OBJECT *, DEVICE_OBJECT *);
IMPORT void     IoDetachDevice(DEVICE_OBJECT *);
IMPORT void     IoDeleteDevice(DEVICE_OBJECT *);
IMPORT NTSTATUS IoRegisterDeviceInterface(DEVICE_OBJECT *, const GUID *, UNICODE_STRING *, UNICODE_STRING *);
IMPORT NTSTATUS IoSetDeviceInterfaceState(UNICODE_STRING *, BOOLEAN);
IMPORT DEVICE_OBJECT *IoGetRelatedDeviceObject(PVOID);
IMPORT IRP     *IoBuildDeviceIoControlRequest(ULONG, DEVICE_OBJECT *, PVOID, ULONG, PVOID, ULONG, BOOLEAN, KEVENT *, IO_STATUS_BLOCK *);
IMPORT NTSTATUS IofCallDriver(DEVICE_OBJECT *, IRP *);
IMPORT void     IofCompleteRequest(IRP *, char);
IMPORT NTSTATUS PoCallDriver(DEVICE_OBJECT *, IRP *);
IMPORT void     PoStartNextPowerIrp(IRP *);
typedef void (*POWER_DONE)(DEVICE_OBJECT *, UCHAR, ULONG, PVOID, IO_STATUS_BLOCK *);
IMPORT NTSTATUS PoRequestPowerIrp(DEVICE_OBJECT *, UCHAR, ULONG, POWER_DONE, PVOID, IRP **);
IMPORT ULONG    PoSetPowerState(DEVICE_OBJECT *, ULONG, ULONG);
IMPORT BOOLEAN  IoCancelIrp(IRP *);
IMPORT void     KeEnterGuardedRegion(void);
IMPORT void     KeLeaveGuardedRegion(void);
IMPORT LONG     KeReadStateEvent(KEVENT *);
IMPORT void     KeClearEvent(KEVENT *);
IMPORT void     KeInitializeEvent(KEVENT *, ULONG, BOOLEAN);
IMPORT ULONG    KeSetEvent(KEVENT *, ULONG, BOOLEAN);
IMPORT NTSTATUS KeWaitForSingleObject(PVOID, ULONG, UCHAR, BOOLEAN, LONGLONG *);
IMPORT NTSTATUS KeDelayExecutionThread(UCHAR, BOOLEAN, LONGLONG *);
IMPORT void     KeEnterCriticalRegion(void);
IMPORT void     KeLeaveCriticalRegion(void);
IMPORT ULONGLONG KeQueryInterruptTime(void);
IMPORT NTSTATUS ZwOpenFile(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, IO_STATUS_BLOCK *, ULONG, ULONG);
IMPORT NTSTATUS ZwClose(HANDLE);
IMPORT NTSTATUS ObReferenceObjectByHandle(HANDLE, ULONG, PVOID, UCHAR, PVOID *, PVOID);
IMPORT void     ObfDereferenceObject(PVOID);
IMPORT void     RtlFreeUnicodeString(UNICODE_STRING *);
IMPORT extern PVOID IoFileObjectType;

/* ---- Interface to Windows (hwn.h) ---- */
#define IOCTL_HWN_SET_STATE   0x00228000U
#define IOCTL_HWN_GET_STATE   0x0022C004U
#define HWN_VIBRATOR          2U
enum { HWN_OFF, HWN_ON, HWN_BLINK, HWN_SLEEP };

typedef struct {
    ULONG Id, Type;
    ULONG Setting[6];                                   /* [0] = intensity, 0..100 */
    ULONG State;
} HWN_SETTINGS;
typedef struct {
    ULONG        Size, Version, Count;
    HWN_SETTINGS Item[1];
} HWN_PACKET;
_Static_assert(sizeof(HWN_PACKET) == 0x30, "HWN packet");

/* {825E8FD3-6467-4A5B-ABFB-BB010734FF4D} */
static const GUID g_vibrator = { 0x825E8FD3U, 0x6467U, 0x4A5BU, { 0xABU, 0xFBU, 0xBBU, 0x01U, 0x07U, 0x34U, 0xFFU, 0x4DU } };

/* ---- qcspmi8996.sys: one byte per request; the connection selects slave and peripheral ---- */
#define IOCTL_SPMI_READ       0x85B5240CU
#define IOCTL_SPMI_WRITE      0x85B52410U
typedef struct { ULONG Bus, Register, Count; UCHAR Value, Pad[3]; } SPMI_REQUEST;
#define SPMI_READ_SIZE        12U

/* ---- PMI8996 haptics block ---- */
#define HAP_TYPE              0x04U    /* 0x15 */
#define HAP_SUBTYPE           0x05U    /* 0x09 */
#define HAP_STATUS            0x0AU
#define   STATUS_BUSY         0x02U
#define   STATUS_SHORT        0x08U    /* latched, blocks the output until cleared */
#define HAP_ENABLE            0x46U
#define HAP_VMAX              0x51U    /* bits 5:1, 116 mV per step */
#define HAP_SHORT_CLEAR       0x59U
#define HAP_PLAY              0x70U
#define HAP_BIT               0x80U

#define HAP_MAX_STEPS         23U      /* 2668 mV; the motor is rated 2700 mV */
#define HAP_MAX_SHORTS        3U       /* after that many in a row: no further tries until the next start */
#define HAP_MIN_PULSE         800000U  /* 80 ms, in 100 ns */
#define HAP_ACTUATOR          0x4CU    /* 0 after a reset of the block, 1 after motor_setup */
#define HAP_BUS_TIMEOUT       5000000  /* 500 ms */
#define HAP_SLEEP_TIMEOUT     30000000 /* 3 s: longest wait for the motor before the system may power down */
#define HAP_BRAKE_LOOKS       10U
#define HAP_BRAKE_LOOK        50000    /* 5 ms, one drive period */

static const struct { UCHAR Register, Value; } g_setup[] = {
    { HAP_PLAY, 0x00U }, { HAP_ENABLE, 0x00U }, { HAP_VMAX, 0x00U },
    { HAP_ACTUATOR, 0x01U },                /* actuator: ERM */
    { 0x4DU, 0x01U },                       /* square wave */
    { 0x4EU, 0x00U },                       /* direct drive, started by software */
    { 0x4FU, 0x00U },                       /* no auto resonance: that is for linear actuators */
    { 0x50U, 0x01U },                       /* slew rate */
    { 0x52U, 0x01U },                       /* current limit 800 mA */
    { 0x53U, 0x01U },                       /* short circuit debounce 8 cycles */
    { 0x54U, 0x1CU }, { 0x55U, 0x04U },     /* drive period 1052 * 5 us */
    { 0x56U, 0x01U },                       /* internal PWM 505 kHz */
    { 0x58U, 0x01U },                       /* PWM capacitor */
    { 0x5CU, 0x0FU },                       /* brake pattern 3, 3, 0, 0 */
    { 0x48U, 0x01U },                       /* brake on */
};

typedef struct {
    DEVICE_OBJECT *Self, *Lower, *Bus;
    HANDLE         BusHandle;
    PVOID          BusFile;
    UNICODE_STRING Link;
    KEVENT         Lock;
    KEVENT         PowerDone;                           /* set while no D-state request is on its way */
    ULONGLONG      Since;
    PVOID          Owner;                               /* file object that switched the motor on */
    HWN_SETTINGS   Last;
    UCHAR          Ready, On, Shorts;
    UCHAR          Powered;                             /* D0, or on its way there */
    volatile UCHAR Asleep;                              /* the system is powering down: motor stays off */
} HAPTICS;

static void clear(PVOID p, ULONG n) {
    for (volatile UCHAR *b = p; n--; ) *b++ = 0U;
}

static void sleep(LONGLONG t) {
    t = -t;
    KeDelayExecutionThread(0, 0, &t);
}

/* An event, not a mutex: the bus requests below need kernel APCs. The critical region keeps the
 * caller's thread from being suspended while it holds the lock. */
static void lock(HAPTICS *h) {
    KeEnterCriticalRegion();
    KeWaitForSingleObject(&h->Lock, 0, 0, 0, 0);
}
static BOOLEAN lock_for(HAPTICS *h, LONGLONG t) {
    t = -t;
    KeEnterCriticalRegion();
    if (KeWaitForSingleObject(&h->Lock, 0, 0, 0, &t) != STATUS_TIMEOUT) return 1;
    KeLeaveCriticalRegion();
    return 0;
}
static void unlock(HAPTICS *h) {
    KeSetEvent(&h->Lock, 0, 0);
    KeLeaveCriticalRegion();
}

/* ---- Registers ---- */
static NTSTATUS bus_call(HAPTICS *h, ULONG code, SPMI_REQUEST *in, ULONG in_size, UCHAR *out) {
    KEVENT done;
    IO_STATUS_BLOCK io = { STATUS_SUCCESS, 0 };
    KeInitializeEvent(&done, 0, 0);
    IRP *irp = IoBuildDeviceIoControlRequest(code, h->Bus, in, in_size, out, out ? 1U : 0U, 0, &done, &io);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    (irp->Stack - 1)->FileObject = h->BusFile;
    NTSTATUS st = IofCallDriver(h->Bus, irp);
    if (st == STATUS_PENDING) {
        LONGLONG t = -(LONGLONG)HAP_BUS_TIMEOUT;
        if (KeWaitForSingleObject(&done, 0, 0, 0, &t) == STATUS_TIMEOUT) {
            /* The request is freed by a special kernel APC in this thread, which then sets the event. With
             * those held off, "not set" proves that it still exists and can be cancelled. */
            KeEnterGuardedRegion();
            if (!KeReadStateEvent(&done)) IoCancelIrp(irp);
            KeLeaveGuardedRegion();
            KeWaitForSingleObject(&done, 0, 0, 0, 0);
        }
        st = io.Status;
    }
    return st;
}

static NTSTATUS reg_read(HAPTICS *h, ULONG reg, UCHAR *value) {
    SPMI_REQUEST r = { 0U, reg, 1U, 0U, { 0U } };
    return bus_call(h, IOCTL_SPMI_READ, &r, SPMI_READ_SIZE, value);
}

static NTSTATUS reg_write(HAPTICS *h, ULONG reg, ULONG value) {
    SPMI_REQUEST r = { 0U, reg, 1U, (UCHAR)value, { 0U } };
    return bus_call(h, IOCTL_SPMI_WRITE, &r, sizeof(r), 0);
}

/* ---- Motor. Lock held. ---- */
static NTSTATUS motor_setup(HAPTICS *h) {
    UCHAR type = 0U, subtype = 0U;
    NTSTATUS st = reg_read(h, HAP_TYPE, &type);
    if (NT_SUCCESS(st)) st = reg_read(h, HAP_SUBTYPE, &subtype);
    if (NT_SUCCESS(st) && (type != 0x15U || subtype != 0x09U)) st = STATUS_NO_SUCH_DEVICE;
    for (ULONG i = 0; NT_SUCCESS(st) && i < sizeof(g_setup) / sizeof(g_setup[0]); ++i)
        st = reg_write(h, g_setup[i].Register, g_setup[i].Value);
    return st;
}

/* ---- Device power. Lock held. ---- */
static void power_done(DEVICE_OBJECT *device, UCHAR minor, ULONG state, PVOID context, IO_STATUS_BLOCK *io) {
    HAPTICS *h = context;
    (void)device;
    (void)minor;
    (void)io;
    PoSetPowerState(h->Self, DEVICE_POWER_STATE, state);
    KeSetEvent(&h->PowerDone, 0, 0);
}

static NTSTATUS power_request(HAPTICS *h, ULONG state) {
    KeWaitForSingleObject(&h->PowerDone, 0, 0, 0, 0);   /* one at a time */
    KeClearEvent(&h->PowerDone);
    NTSTATUS st = PoRequestPowerIrp(h->Self, IRP_MN_SET_POWER, state, power_done, h, 0);
    if (st == STATUS_PENDING) return STATUS_SUCCESS;
    KeSetEvent(&h->PowerDone, 0, 0);
    return NT_SUCCESS(st) ? STATUS_DEVICE_NOT_READY : st;
}

static NTSTATUS power_up(HAPTICS *h) {
    if (h->Powered) return STATUS_SUCCESS;
    if (h->Asleep) return STATUS_DEVICE_NOT_READY;
    NTSTATUS st = power_request(h, POWER_DEVICE_D0);
    if (!NT_SUCCESS(st)) return st;
    h->Powered = 1U;
    KeWaitForSingleObject(&h->PowerDone, 0, 0, 0, 0);
    UCHAR actuator = 0U;
    st = reg_read(h, HAP_ACTUATOR, &actuator);
    if (NT_SUCCESS(st) && actuator != 1U) st = motor_setup(h);
    return st;
}

/* Does not wait, so it is safe inside IRP_MN_START_DEVICE. */
static void power_down(HAPTICS *h) {
    if (h->Powered && !h->On && NT_SUCCESS(power_request(h, POWER_DEVICE_D3))) h->Powered = 0U;
}

/* Every write is tried, whatever happened to the one before it. Returns the first error; the motor then
 * still counts as on, so that the next request switches it off again. */
static NTSTATUS motor_off(HAPTICS *h) {
    if (!h->On) return STATUS_SUCCESS;
    ULONGLONG ran = KeQueryInterruptTime() - h->Since;
    if (ran < HAP_MIN_PULSE) sleep((LONGLONG)(HAP_MIN_PULSE - ran));
    NTSTATUS st = reg_write(h, HAP_PLAY, 0U);
    UCHAR status = STATUS_BUSY;
    for (ULONG i = 0; i < HAP_BRAKE_LOOKS; ++i) {       /* let the block brake the motor */
        sleep(HAP_BRAKE_LOOK);
        if (!NT_SUCCESS(reg_read(h, HAP_STATUS, &status)) || !(status & STATUS_BUSY)) break;
    }
    NTSTATUS st2 = reg_write(h, HAP_ENABLE, 0U);
    NTSTATUS st3 = reg_write(h, HAP_VMAX, 0U);
    if (NT_SUCCESS(st)) st = NT_SUCCESS(st2) ? st3 : st2;
    if (NT_SUCCESS(st)) {
        h->On = 0U;
        h->Owner = 0;
    }
    return st;
}

static NTSTATUS motor_on(HAPTICS *h, ULONG intensity, PVOID owner) {
    if (intensity == 0U) return motor_off(h);
    if (intensity > 100U) intensity = 100U;
    ULONG steps = (HAP_MAX_STEPS * intensity + 99U) / 100U;
    if (h->On) {                                        /* running: only the strength can change */
        h->Owner = owner;
        return reg_write(h, HAP_VMAX, steps << 1);
    }
    UCHAR status = 0U;
    NTSTATUS st = power_up(h);
    if (NT_SUCCESS(st)) st = reg_read(h, HAP_STATUS, &status);
    if (!NT_SUCCESS(st)) return st;
    if (!(status & STATUS_SHORT)) {
        h->Shorts = 0U;
    } else {
        if (h->Shorts >= HAP_MAX_SHORTS) return STATUS_DEVICE_HARDWARE_ERROR;
        h->Shorts++;
        st = reg_write(h, HAP_SHORT_CLEAR, 1U);
    }
    /* From here on something may run, so any failure ends in motor_off. */
    h->On = 1U;
    h->Owner = owner;
    h->Since = KeQueryInterruptTime();
    if (NT_SUCCESS(st)) st = reg_write(h, HAP_VMAX, steps << 1);
    if (NT_SUCCESS(st)) st = reg_write(h, HAP_ENABLE, HAP_BIT);
    if (NT_SUCCESS(st)) st = reg_write(h, HAP_PLAY, HAP_BIT);
    if (!NT_SUCCESS(st)) (void)motor_off(h);
    return st;
}

/* ---- Requests ---- */
static NTSTATUS set_state(HAPTICS *h, const HWN_PACKET *p, ULONG size, PVOID owner) {
    if (!p || size < sizeof(*p) || p->Count != 1U || p->Item[0].Id != 0U) return STATUS_INVALID_PARAMETER;
    const HWN_SETTINGS *s = &p->Item[0];
    NTSTATUS st = STATUS_DEVICE_NOT_READY;
    lock(h);
    if (h->Ready) {
        switch (s->State) {
        case HWN_ON:    st = motor_on(h, s->Setting[0], owner); break;
        case HWN_OFF:
        case HWN_SLEEP: st = motor_off(h); break;
        case HWN_BLINK: st = STATUS_SUCCESS; break;     /* for lights; Qualcomm's driver ignores it too */
        default:        st = STATUS_INVALID_PARAMETER; break;
        }
        if (NT_SUCCESS(st)) h->Last = *s;
        power_down(h);
    }
    unlock(h);
    return st;
}

static NTSTATUS get_state(HAPTICS *h, HWN_PACKET *p, ULONG size) {
    if (!p || size < sizeof(*p)) return STATUS_BUFFER_TOO_SMALL;
    lock(h);
    p->Size = sizeof(*p);
    p->Version = 1U;
    p->Count = 1U;
    p->Item[0] = h->Last;
    p->Item[0].Type = HWN_VIBRATOR;
    unlock(h);
    return STATUS_SUCCESS;
}

static NTSTATUS complete(IRP *irp, NTSTATUS st, ULONG information) {
    irp->IoStatus.Status = st;
    irp->IoStatus.Information = information;
    IofCompleteRequest(irp, 0);
    return st;
}

static NTSTATUS on_file(DEVICE_OBJECT *fdo, IRP *irp) {
    HAPTICS *h = fdo->DeviceExtension;
    IO_STACK_LOCATION *sl = irp->Stack;
    if (sl->MajorFunction == IRP_MJ_CLEANUP) {          /* a program that ends must not leave it running */
        lock(h);
        if (h->Ready && h->On && h->Owner == sl->FileObject) {
            (void)motor_off(h);
            power_down(h);
        }
        unlock(h);
    }
    return complete(irp, STATUS_SUCCESS, 0U);
}

static NTSTATUS on_control(DEVICE_OBJECT *fdo, IRP *irp) {
    HAPTICS *h = fdo->DeviceExtension;
    IO_STACK_LOCATION *sl = irp->Stack;
    if (sl->u.Ioctl.Code == IOCTL_HWN_SET_STATE)
        return complete(irp, set_state(h, irp->SystemBuffer, sl->u.Ioctl.InputLength, sl->FileObject), 0U);
    if (sl->u.Ioctl.Code == IOCTL_HWN_GET_STATE) {
        NTSTATUS st = get_state(h, irp->SystemBuffer, sl->u.Ioctl.OutputLength);
        return complete(irp, st, NT_SUCCESS(st) ? sizeof(HWN_PACKET) : 0U);
    }
    return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0U);
}

/* ---- Plug and Play ---- */
static NTSTATUS bus_open(HAPTICS *h, const RESOURCE_LIST *list) {
    static const WCHAR prefix[] = L"\\Device\\RESOURCE_HUB\\";
    enum { PREFIX = sizeof(prefix) / sizeof(WCHAR) - 1 };
    WCHAR path[PREFIX + 16];
    const RESOURCE *r = 0;
    for (ULONG i = 0; list && list->ListCount && i < list->Count && !r; ++i)
        if (list->Item[i].Type == 0x84U /* connection */ && list->Item[i].Class == 2U /* serial */) r = &list->Item[i];
    if (!r) return STATUS_NO_SUCH_DEVICE;
    for (ULONG i = 0; i < PREFIX; ++i) path[i] = prefix[i];
    for (ULONG i = 0; i < 16U; ++i) {
        ULONG digit = (i < 8U ? r->IdHigh : r->IdLow) >> (28U - 4U * (i & 7U)) & 15U;
        path[PREFIX + i] = (WCHAR)(digit < 10U ? '0' + digit : 'a' + digit - 10U);
    }
    UNICODE_STRING name = { sizeof(path), sizeof(path), path };
    OBJECT_ATTRIBUTES oa = { sizeof(oa), 0, &name, 0x240U /* case insensitive, kernel handle */, 0, 0 };
    IO_STATUS_BLOCK io;
    NTSTATUS st = ZwOpenFile(&h->BusHandle, 0x0012019FU /* read and write */, &oa, &io, 3U, 0x40U /* not a directory */);
    if (!NT_SUCCESS(st)) {
        h->BusHandle = 0;
        return st;
    }
    st = ObReferenceObjectByHandle(h->BusHandle, 0U, IoFileObjectType, 0, &h->BusFile, 0);
    if (NT_SUCCESS(st)) h->Bus = IoGetRelatedDeviceObject(h->BusFile);
    else h->BusFile = 0;
    return st;
}

static void device_stop(HAPTICS *h) {
    if (h->Ready) IoSetDeviceInterfaceState(&h->Link, 0);
    lock(h);
    if (h->Ready) (void)motor_off(h);
    h->Ready = h->On = 0U;
    h->Owner = 0;
    KeWaitForSingleObject(&h->PowerDone, 0, 0, 0, 0);   /* the device object may be deleted next */
    if (h->BusFile) ObfDereferenceObject(h->BusFile);
    if (h->BusHandle) ZwClose(h->BusHandle);
    h->BusFile = h->BusHandle = 0;
    h->Bus = 0;
    unlock(h);
}

static NTSTATUS device_start(HAPTICS *h, const RESOURCE_LIST *list) {
    lock(h);
    h->Shorts = 0U;
    h->Powered = 1U;                                    /* a started device is in D0 */
    NTSTATUS st = bus_open(h, list);
    if (NT_SUCCESS(st)) st = motor_setup(h);
    if (NT_SUCCESS(st)) {
        h->Ready = 1U;
        power_down(h);
    }
    unlock(h);
    if (NT_SUCCESS(st)) st = IoSetDeviceInterfaceState(&h->Link, 1);
    if (!NT_SUCCESS(st)) device_stop(h);
    return st;
}

static NTSTATUS lower_done(DEVICE_OBJECT *fdo, IRP *irp, PVOID event) {
    (void)fdo;
    (void)irp;
    KeSetEvent(event, 0, 0);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS call_lower_and_wait(HAPTICS *h, IRP *irp) {
    KEVENT done;
    IO_STACK_LOCATION *next = irp->Stack - 1;
    KeInitializeEvent(&done, 0, 0);
    *next = *irp->Stack;
    next->Completion = lower_done;
    next->Context = &done;
    next->Control = 0xE0U;                              /* on success, error and cancel */
    if (IofCallDriver(h->Lower, irp) == STATUS_PENDING) KeWaitForSingleObject(&done, 0, 0, 0, 0);
    return irp->IoStatus.Status;
}

static void skip(IRP *irp) {
    irp->CurrentLocation++;
    irp->Stack++;
}

static NTSTATUS on_pnp(DEVICE_OBJECT *fdo, IRP *irp) {
    HAPTICS *h = fdo->DeviceExtension;
    DEVICE_OBJECT *lower = h->Lower;
    NTSTATUS st;
    switch (irp->Stack->MinorFunction) {
    case IRP_MN_START_DEVICE:
        st = call_lower_and_wait(h, irp);
        if (NT_SUCCESS(st)) st = device_start(h, irp->Stack->u.Start.Translated);
        return complete(irp, st, 0U);
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
        device_stop(h);
        irp->IoStatus.Status = STATUS_SUCCESS;
        break;
    case IRP_MN_REMOVE_DEVICE:
        /* Sent after the last handle is closed, so no other request can be in this driver. */
        device_stop(h);
        irp->IoStatus.Status = STATUS_SUCCESS;
        skip(irp);
        st = IofCallDriver(lower, irp);
        IoDetachDevice(lower);
        RtlFreeUnicodeString(&h->Link);
        IoDeleteDevice(fdo);
        return st;
    }
    skip(irp);
    return IofCallDriver(lower, irp);
}

/* ---- Power requests ---- */
static NTSTATUS power_pass(HAPTICS *h, IRP *irp) {
    PoStartNextPowerIrp(irp);
    skip(irp);
    return PoCallDriver(h->Lower, irp);
}

static void sleep_done(DEVICE_OBJECT *device, UCHAR minor, ULONG state, PVOID context, IO_STATUS_BLOCK *io) {
    IRP *irp = context;                                 /* the system request that waited for D3 */
    HAPTICS *h = irp->Stack->DeviceObject->DeviceExtension;
    (void)device;
    (void)minor;
    (void)io;
    PoSetPowerState(h->Self, DEVICE_POWER_STATE, state);
    KeSetEvent(&h->PowerDone, 0, 0);
    PoStartNextPowerIrp(irp);
    IofCompleteRequest(irp, 0);
}

/* The lower drivers have finished the system request. Now the device goes to D3, then the request ends. */
static NTSTATUS sleep_lower_done(DEVICE_OBJECT *fdo, IRP *irp, PVOID context) {
    HAPTICS *h = context;
    (void)fdo;
    KeClearEvent(&h->PowerDone);
    if (PoRequestPowerIrp(h->Self, IRP_MN_SET_POWER, POWER_DEVICE_D3, sleep_done, irp, 0) == STATUS_PENDING)
        return STATUS_MORE_PROCESSING_REQUIRED;
    KeSetEvent(&h->PowerDone, 0, 0);
    PoStartNextPowerIrp(irp);
    return STATUS_SUCCESS;
}

static NTSTATUS on_power(DEVICE_OBJECT *fdo, IRP *irp) {
    HAPTICS *h = fdo->DeviceExtension;
    IO_STACK_LOCATION *sl = irp->Stack;
    /* Device requests are our own (power_request waits for them with the lock held): never lock here. */
    if (sl->MinorFunction != IRP_MN_SET_POWER || sl->u.Power.Type != SYSTEM_POWER_STATE) return power_pass(h, irp);
    if (sl->u.Power.State <= POWER_SYSTEM_WORKING) {
        h->Asleep = 0U;                                 /* D0 only when the motor is needed */
        return power_pass(h, irp);
    }
    /* Sleep or shutdown. The bus still works: it is below us and gets this request after us. */
    h->Asleep = 1U;
    UCHAR was_on = 0U;
    if (lock_for(h, HAP_SLEEP_TIMEOUT)) {               /* never hold up a shutdown for a vibration */
        if (h->Ready) (void)motor_off(h);
        h->On = 0U;                                     /* even if that failed: the bus is about to go */
        h->Owner = 0;
        was_on = h->Powered;
        h->Powered = 0U;
        if (was_on) KeWaitForSingleObject(&h->PowerDone, 0, 0, 0, 0);
        unlock(h);
    }
    if (!was_on) return power_pass(h, irp);
    sl->Control |= 1U;                                  /* IoMarkIrpPending */
    IO_STACK_LOCATION *next = sl - 1;
    *next = *sl;
    next->Completion = sleep_lower_done;
    next->Context = h;
    next->Control = 0xE0U;
    PoCallDriver(h->Lower, irp);
    return STATUS_PENDING;
}

static NTSTATUS on_other(DEVICE_OBJECT *fdo, IRP *irp) {
    HAPTICS *h = fdo->DeviceExtension;
    skip(irp);
    return IofCallDriver(h->Lower, irp);
}

static NTSTATUS add_device(DRIVER_OBJECT *driver, DEVICE_OBJECT *pdo) {
    DEVICE_OBJECT *fdo;
    NTSTATUS st = IoCreateDevice(driver, sizeof(HAPTICS), 0, 0x22U /* unknown */, 0x100U /* secure open */, 0, &fdo);
    if (!NT_SUCCESS(st)) return st;
    HAPTICS *h = fdo->DeviceExtension;
    clear(h, sizeof(*h));
    h->Self = fdo;
    KeInitializeEvent(&h->PowerDone, 0U, 1);
    KeInitializeEvent(&h->Lock, 1U /* one waiter at a time */, 1);
    st = IoRegisterDeviceInterface(pdo, &g_vibrator, 0, &h->Link);
    if (NT_SUCCESS(st)) {
        h->Lower = IoAttachDeviceToDeviceStack(fdo, pdo);
        if (h->Lower) {
            fdo->Flags |= h->Lower->Flags & 0x2000U;    /* DO_POWER_PAGABLE */
            fdo->Flags &= ~0x80U;                       /* DO_DEVICE_INITIALIZING */
            return STATUS_SUCCESS;
        }
        RtlFreeUnicodeString(&h->Link);
        st = STATUS_NO_SUCH_DEVICE;
    }
    IoDeleteDevice(fdo);
    return st;
}

static void unload(DRIVER_OBJECT *driver) {
    (void)driver;
}

NTSTATUS DriverEntry(DRIVER_OBJECT *driver, UNICODE_STRING *path) {
    (void)path;
    for (ULONG i = 0; i < 28U; ++i) driver->MajorFunction[i] = on_other;
    driver->MajorFunction[IRP_MJ_CREATE] = on_file;
    driver->MajorFunction[IRP_MJ_CLOSE] = on_file;
    driver->MajorFunction[IRP_MJ_CLEANUP] = on_file;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = on_control;
    driver->MajorFunction[IRP_MJ_PNP] = on_pnp;
    driver->MajorFunction[IRP_MJ_POWER] = on_power;
    driver->DriverExtension->AddDevice = add_device;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
