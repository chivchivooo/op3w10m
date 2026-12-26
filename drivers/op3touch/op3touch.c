/*
 * op3touch.sys — Native ARM32 Windows 10 Mobile WDM HID Minidriver
 * for OnePlus 3 (MSM8996) Synaptics S3718AR (RMI4 over BLSP2 QUP6 I2C).
 *
 * All WDM / HIDCLASS struct offsets binary-verified against retail W10M
 * 10.0.14393.953 ARM32 (hidclass.sys, hidusb.sys, BasicDisplay.sys).
 */
#include <stdint.h>
#include "op3_oobe_zoom.h"

typedef int32_t  NTSTATUS;
typedef uint8_t  BOOLEAN;
typedef uint8_t  UCHAR;
typedef uint16_t USHORT;
typedef uint16_t WCHAR;
typedef uint32_t ULONG;
typedef uint32_t KIRQL;
typedef uint32_t KSPIN_LOCK;
typedef uint64_t ULONGLONG;
typedef int64_t  LONGLONG;
typedef void    *PVOID;
typedef void    *HANDLE;

#define STATUS_SUCCESS                ((NTSTATUS)0x00000000L)
#define STATUS_PENDING                ((NTSTATUS)0x00000103L)
#define STATUS_MORE_PROCESSING_REQ    ((NTSTATUS)0xC0000016L)
#define STATUS_BUFFER_TOO_SMALL       ((NTSTATUS)0xC0000023L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#define STATUS_NOT_SUPPORTED          ((NTSTATUS)0xC00000BBL)
#define STATUS_CANCELLED              ((NTSTATUS)0xC0000120L)
#define STATUS_DEVICE_NOT_CONNECTED   ((NTSTATUS)0xC000009DL)
#define NT_SUCCESS(s)                 ((NTSTATUS)(s) >= 0)

#define IRP_MJ_CREATE                   0x00
#define IRP_MJ_CLOSE                    0x02
#define IRP_MJ_WRITE                    0x04
#define IRP_MJ_INTERNAL_DEVICE_CONTROL  0x0F
#define IRP_MJ_POWER                    0x16
#define IRP_MJ_SYSTEM_CONTROL           0x17
#define IRP_MJ_PNP                      0x1B

#define IRP_MN_START_DEVICE             0x00
#define IRP_MN_QUERY_REMOVE_DEVICE      0x01
#define IRP_MN_REMOVE_DEVICE            0x02
#define IRP_MN_CANCEL_REMOVE_DEVICE     0x03
#define IRP_MN_STOP_DEVICE              0x04
#define IRP_MN_QUERY_STOP_DEVICE        0x05
#define IRP_MN_CANCEL_STOP_DEVICE       0x06
#define IRP_MN_SURPRISE_REMOVAL         0x17

#define IOCTL_HID_GET_DEVICE_DESCRIPTOR  0x000B0003U
#define IOCTL_HID_GET_REPORT_DESCRIPTOR  0x000B0007U
#define IOCTL_HID_READ_REPORT            0x000B000BU
#define IOCTL_HID_ACTIVATE_DEVICE        0x000B001FU
#define IOCTL_HID_DEACTIVATE_DEVICE      0x000B0023U
#define IOCTL_HID_GET_DEVICE_ATTRIBUTES  0x000B0027U
#define IOCTL_HID_GET_FEATURE            0x000B0192U
#define IOCTL_HID_SET_FEATURE            0x000B0191U

#define PAGE_READWRITE_NOCACHE           0x00000204U
#define DO_DEVICE_INITIALIZING           0x00000080U
#define SL_PENDING_RETURNED              0x01U

/* ---- Minimal binary-verified ARM32 WDM structures ---- */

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
    ULONG raw[4]; /* KEVENT is 16 bytes, 4-byte aligned on 32-bit NT (KeInitializeEvent executes STRD!) */
} KEVENT;
_Static_assert(sizeof(KEVENT) == 16U && _Alignof(KEVENT) == 4U, "KEVENT must be 16B and 4B-aligned for ARMv7 STRD/LDREX");

struct _DEVICE_OBJECT;
struct _DRIVER_OBJECT;
struct _IRP;

typedef NTSTATUS (*PDRIVER_DISPATCH)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef NTSTATUS (*PDRIVER_ADD_DEVICE)(struct _DRIVER_OBJECT *, struct _DEVICE_OBJECT *);
typedef void     (*PDRIVER_UNLOAD)(struct _DRIVER_OBJECT *);
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(struct _DEVICE_OBJECT *, struct _IRP *, PVOID);
typedef void     (*PDRIVER_CANCEL)(struct _DEVICE_OBJECT *, struct _IRP *);

typedef struct {
    struct _DRIVER_OBJECT *DriverObject;
    PDRIVER_ADD_DEVICE     AddDevice;
} DRIVER_EXTENSION;

typedef struct _DRIVER_OBJECT {
    uint8_t           pad0[0x18];
    DRIVER_EXTENSION *DriverExtension;      /* +0x18 */
    uint8_t           pad1[0x34 - 0x1C];
    PDRIVER_UNLOAD    DriverUnload;         /* +0x34 */
    PDRIVER_DISPATCH  MajorFunction[28];    /* +0x38..0xA7 */
} DRIVER_OBJECT;

typedef struct _DEVICE_OBJECT {
    uint8_t pad0[0x1C];
    ULONG   Flags;                          /* +0x1C */
    uint8_t pad1[0x28 - 0x20];
    PVOID   DeviceExtension;                /* +0x28 */
} DEVICE_OBJECT;

/* ARM32 IO_STACK_LOCATION: sizeof == 0x28 (verified in hidusb.sys 0x11c74) */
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
        struct {
            PVOID AllocatedResources;       /* +0x08 */
            PVOID AllocatedResourcesTrans;  /* +0x0C */
        } StartDevice;
        ULONG raw[4];                       /* +0x08..0x17 */
    } Parameters;
    DEVICE_OBJECT         *DeviceObject;    /* +0x18 */
    PVOID                  FileObject;      /* +0x1C */
    PIO_COMPLETION_ROUTINE CompletionRoutine;/* +0x20 */
    PVOID                  Context;         /* +0x24 */
} IO_STACK_LOCATION;

typedef struct _IRP {
    uint8_t            pad0[0x18];
    IO_STATUS_BLOCK    IoStatus;            /* +0x18 (Status +0x18, Info +0x1C) */
    UCHAR              RequestorMode;       /* +0x20 */
    BOOLEAN            PendingReturned;     /* +0x21 */
    int8_t             StackCount;          /* +0x22 */
    int8_t             CurrentLocation;     /* +0x23 */
    BOOLEAN            Cancel;              /* +0x24 */
    UCHAR              CancelIrql;          /* +0x25 */
    UCHAR              ApcEnvironment;      /* +0x26 */
    UCHAR              AllocationFlags;     /* +0x27 */
    uint8_t            pad1[0x38 - 0x28];
    PDRIVER_CANCEL     CancelRoutine;       /* +0x38 */
    PVOID              UserBuffer;          /* +0x3C */
    uint8_t            pad2[0x60 - 0x40];
    IO_STACK_LOCATION *CurrentStackLocation;/* +0x60 */
} IRP;

/* HIDCLASS structures (verified in hidclass.sys & hidusb.sys) */
typedef struct {
    ULONG          Revision;                /* +0x00 = 1 */
    DRIVER_OBJECT *DriverObject;            /* +0x04 */
    UNICODE_STRING *RegistryPath;           /* +0x08 */
    ULONG          DeviceExtensionSize;     /* +0x0C */
    BOOLEAN        DevicesArePolled;        /* +0x10 */
    UCHAR          Reserved[3];
} HID_MINIDRIVER_REGISTRATION;

typedef struct {
    DEVICE_OBJECT *PhysicalDeviceObject;    /* +0x00 */
    DEVICE_OBJECT *NextDeviceObject;        /* +0x04 */
    PVOID          MiniDeviceExtension;     /* +0x08 */
} HID_DEVICE_EXTENSION;

typedef struct __attribute__((packed)) {
    UCHAR  bLength;
    UCHAR  bDescriptorType;
    USHORT bcdHID;
    UCHAR  bCountry;
    UCHAR  bNumDescriptors;
    UCHAR  bReportType;
    USHORT wReportLength;
} HID_DESCRIPTOR;

typedef struct {
    ULONG  Size;                            /* 0x20 */
    USHORT VendorID;
    USHORT ProductID;
    USHORT VersionNumber;
    USHORT Reserved[11];
} HID_DEVICE_ATTRIBUTES;

typedef struct {
    UCHAR *reportBuffer;
    ULONG  reportBufferLen;
    UCHAR  reportId;
} HID_XFER_PACKET;

#pragma pack(push, 4)
typedef struct {
    UCHAR  Type;
    UCHAR  ShareDisposition;
    USHORT Flags;
    union {
        struct {
            ULONGLONG Start;
            ULONG     Length;
        } Generic;
        struct {
            UCHAR Class;      /* +0x04: 2 = CM_RESOURCE_CONNECTION_CLASS_SERIAL */
            UCHAR Type;       /* +0x05: 1 = CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C */
            UCHAR Reserved1;  /* +0x06 */
            UCHAR Reserved2;  /* +0x07 */
            ULONG IdLowPart;  /* +0x08 */
            ULONG IdHighPart; /* +0x0C */
        } Connection;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR;

typedef struct {
    ULONG  InterfaceType;
    ULONG  BusNumber;
    USHORT Version;
    USHORT Revision;
    ULONG  Count;
    CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1];
} CM_FULL_RESOURCE_DESCRIPTOR;

typedef struct {
    ULONG Count;
    CM_FULL_RESOURCE_DESCRIPTOR List[1];
} CM_RESOURCE_LIST;
#pragma pack(pop)

typedef struct {
    ULONG  Data1;
    USHORT Data2;
    USHORT Data3;
    UCHAR  Data4[8];
} GUID;

#define IOCTL_TR_EXECUTE_FUNCTION        0x00568004U
#define FILE_READ_DATA_WRITE_DATA        0x0012019FU /* FILE_ALL_ACCESS / GENERIC_RW */

typedef struct {
    ULONG    Reserved[3];        /* +0x00..+0x0B = 0 */
    ULONG    FunctionCode;       /* +0x0C = 0 (SecureAppServiceSend) */
    LONGLONG InputBufferPtr;     /* +0x10 */
    ULONGLONG InputBufferLen;    /* +0x18 */
    LONGLONG OutputBufferPtr;    /* +0x20 */
    ULONGLONG OutputBufferLen;   /* +0x28 */
} TR_EXECUTE_IN;

typedef struct {
    ULONG BytesWritten;
    ULONG Reserved[3];
} TR_EXECUTE_OUT;

/* {2A51AA84-2DFF-468C-9629-B50103B969D9} — QcTrEE fpctzapp.mbn service */
static const GUID g_guid_fpctzapp = {
    0x2A51AA84U, 0x2DFFU, 0x468CU,
    { 0x96U, 0x29U, 0xB5U, 0x01U, 0x03U, 0xB9U, 0x69U, 0xD9U }
};

/* {6FE69556-704A-47A0-8F24-C28D936FDA47} — GUID_CONSOLE_DISPLAY_STATE (0=Off, 1=On, 2=Dimmed) */
static const GUID g_guid_console_display_state = {
    0x6FE69556U, 0x704AU, 0x47A0U,
    { 0x8FU, 0x24U, 0xC2U, 0x8DU, 0x93U, 0x6FU, 0xDAU, 0x47U }
};

typedef NTSTATUS (*PPOWER_SETTING_CALLBACK)(const GUID *, PVOID, ULONG, PVOID);

/* ---- Kernel / HAL / HIDCLASS imports ---- */
__declspec(dllimport) NTSTATUS HidRegisterMinidriver(HID_MINIDRIVER_REGISTRATION *);
__declspec(dllimport) NTSTATUS IofCallDriver(DEVICE_OBJECT *, IRP *);
__declspec(dllimport) void     IofCompleteRequest(IRP *, int8_t);
__declspec(dllimport) BOOLEAN  IoCancelIrp(IRP *);
__declspec(dllimport) void     PoStartNextPowerIrp(IRP *);
__declspec(dllimport) NTSTATUS PoCallDriver(DEVICE_OBJECT *, IRP *);
__declspec(dllimport) NTSTATUS PoRegisterPowerSettingCallback(DEVICE_OBJECT *, const GUID *, PPOWER_SETTING_CALLBACK, PVOID, PVOID *);
__declspec(dllimport) NTSTATUS PoUnregisterPowerSettingCallback(PVOID);
__declspec(dllimport) void     IoAcquireCancelSpinLock(KIRQL *);
__declspec(dllimport) void     IoReleaseCancelSpinLock(KIRQL);
__declspec(dllimport) NTSTATUS IoGetDeviceInterfaces(const GUID *, DEVICE_OBJECT *, ULONG, WCHAR **);
__declspec(dllimport) NTSTATUS IoGetDeviceObjectPointer(UNICODE_STRING *, ULONG, PVOID *, DEVICE_OBJECT **);
__declspec(dllimport) IRP     *IoBuildDeviceIoControlRequest(ULONG, DEVICE_OBJECT *, PVOID, ULONG, PVOID, ULONG, BOOLEAN, KEVENT *, IO_STATUS_BLOCK *);
__declspec(dllimport) IRP     *IoBuildSynchronousFsdRequest(ULONG, DEVICE_OBJECT *, PVOID, ULONG, LONGLONG *, KEVENT *, IO_STATUS_BLOCK *);
__declspec(dllimport) void     ExFreePool(PVOID);
__declspec(dllimport) ULONG    ExSetTimerResolution(ULONG, BOOLEAN);
__declspec(dllimport) NTSTATUS ExCreateCallback(PVOID *, OBJECT_ATTRIBUTES *, BOOLEAN, BOOLEAN);
__declspec(dllimport) PVOID    ExRegisterCallback(PVOID, void (*)(PVOID, PVOID, PVOID), PVOID);
__declspec(dllimport) void     ExUnregisterCallback(PVOID);
__declspec(dllimport) void     KeInitializeSpinLock(KSPIN_LOCK *);
__declspec(dllimport) KIRQL    KeAcquireSpinLockRaiseToDpc(KSPIN_LOCK *);
__declspec(dllimport) void     KeReleaseSpinLock(KSPIN_LOCK *, KIRQL);
__declspec(dllimport) void     KeInitializeEvent(KEVENT *, ULONG, BOOLEAN);
__declspec(dllimport) void     KeClearEvent(KEVENT *);
__declspec(dllimport) ULONG    KeSetEvent(KEVENT *, ULONG, BOOLEAN);
__declspec(dllimport) NTSTATUS KeWaitForSingleObject(PVOID, ULONG, UCHAR, BOOLEAN, LONGLONG *);
__declspec(dllimport) NTSTATUS KeWaitForMultipleObjects(ULONG, PVOID *, ULONG, ULONG, UCHAR, BOOLEAN, LONGLONG *, PVOID);
__declspec(dllimport) NTSTATUS KeDelayExecutionThread(UCHAR, BOOLEAN, LONGLONG *);
__declspec(dllimport) ULONGLONG KeQueryInterruptTime(void);
__declspec(dllimport) ULONGLONG KeQueryInterruptTimePrecise(ULONGLONG *);
__declspec(dllimport) PVOID    KeGetCurrentThread(void);
__declspec(dllimport) int32_t  KeSetPriorityThread(PVOID, int32_t);
__declspec(dllimport) ULONG    KeSetSystemAffinityThreadEx(ULONG);
__declspec(dllimport) void     KeRevertToUserAffinityThreadEx(ULONG);
__declspec(dllimport) ULONG    KeGetCurrentProcessorNumberEx(PVOID);
__declspec(dllimport) NTSTATUS PsCreateSystemThread(HANDLE *, ULONG, PVOID, HANDLE, PVOID, void (*)(PVOID), PVOID);
__declspec(dllimport) NTSTATUS PsTerminateSystemThread(NTSTATUS);
__declspec(dllimport) NTSTATUS ObReferenceObjectByHandle(HANDLE, ULONG, PVOID, UCHAR, PVOID *, PVOID);
__declspec(dllimport) void     ObfDereferenceObject(PVOID);
__declspec(dllimport) NTSTATUS ZwClose(HANDLE);
__declspec(dllimport) NTSTATUS ZwWaitForSingleObject(HANDLE, BOOLEAN, LONGLONG *);
__declspec(dllimport) NTSTATUS ZwOpenKey(HANDLE *, ULONG, OBJECT_ATTRIBUTES *);
__declspec(dllimport) NTSTATUS ZwUpdateWnfStateData(const ULONG *, const void *, ULONG, const GUID *, const void *, ULONG, ULONG);
__declspec(dllimport) void     KeEnterGuardedRegion(void);
__declspec(dllimport) void     KeLeaveGuardedRegion(void);
__declspec(dllimport) int32_t  KeReadStateEvent(KEVENT *);
__declspec(dllimport) PVOID    MmMapIoSpaceEx(ULONGLONG, ULONG, ULONG);
__declspec(dllimport) void     MmUnmapIoSpace(PVOID, ULONG);
__declspec(dllimport) void     KeStallExecutionProcessor(ULONG);
__declspec(dllimport) void     RtlInitUnicodeString(UNICODE_STRING *, const WCHAR *);
__declspec(dllimport) NTSTATUS ZwCreateKey(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, ULONG, UNICODE_STRING *, ULONG, ULONG *);
__declspec(dllimport) NTSTATUS ZwSetValueKey(HANDLE, UNICODE_STRING *, ULONG, ULONG, PVOID, ULONG);
__declspec(dllimport) NTSTATUS ZwFlushKey(HANDLE);

/* ---- Static compile-time ABI assertions ---- */
_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28, "IO_STACK_LOCATION must be 0x28 on ARM32");
_Static_assert(__builtin_offsetof(IO_STACK_LOCATION, Parameters.DeviceIoControl.IoControlCode) == 0x10, "IoControlCode must be +0x10");
_Static_assert(__builtin_offsetof(IRP, IoStatus) == 0x18, "IRP.IoStatus must be +0x18");
_Static_assert(__builtin_offsetof(IRP, UserBuffer) == 0x3C, "IRP.UserBuffer must be +0x3C");
_Static_assert(__builtin_offsetof(IRP, CurrentStackLocation) == 0x60, "IRP.CurrentStackLocation must be +0x60");
_Static_assert(sizeof(HID_DEVICE_ATTRIBUTES) == 0x20, "HID_DEVICE_ATTRIBUTES must be 0x20");
_Static_assert(sizeof(HID_DESCRIPTOR) == 9, "HID_DESCRIPTOR must be 9");
_Static_assert(sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR) == 16, "CM_PARTIAL_RESOURCE_DESCRIPTOR must be 16");
_Static_assert(__builtin_offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Generic.Start) == 4, "Start must be +0x04");
_Static_assert(__builtin_offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Generic.Length) == 12, "Length must be +0x0C");
_Static_assert(__builtin_offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Connection.Class) == 4, "Connection.Class must be +0x04");
_Static_assert(__builtin_offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Connection.Type) == 5, "Connection.Type must be +0x05");
_Static_assert(__builtin_offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Connection.IdLowPart) == 8, "Connection.IdLowPart must be +0x08");
_Static_assert(__builtin_offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Connection.IdHighPart) == 12, "Connection.IdHighPart must be +0x0C");
_Static_assert(sizeof(TR_EXECUTE_IN) == 0x30, "TR_EXECUTE_IN must be 0x30");
_Static_assert(sizeof(TR_EXECUTE_OUT) == 0x10, "TR_EXECUTE_OUT must be 0x10");

/* ---- Inline WDM helpers ---- */
static inline void io_skip_stack(IRP *irp) {
    irp->CurrentLocation++;
    irp->CurrentStackLocation++;
}

static inline void io_copy_stack_to_next(IRP *irp) {
    const ULONG *src = (const ULONG *)irp->CurrentStackLocation;
    IO_STACK_LOCATION *next = irp->CurrentStackLocation - 1;
    ULONG *dst = (ULONG *)next;
    for (int i = 0; i < 8; ++i) dst[i] = src[i];
    next->Control = 0;
}

static inline void io_set_completion(IRP *irp, PIO_COMPLETION_ROUTINE fn, PVOID ctx) {
    IO_STACK_LOCATION *next = irp->CurrentStackLocation - 1;
    next->CompletionRoutine = fn;
    next->Context = ctx;
    next->Control = 0xE0; /* SUCCESS | ERROR | CANCEL */
}

static inline void mem_copy(void *dst, const void *src, ULONG n) {
    UCHAR *d = (UCHAR *)dst;
    const UCHAR *s = (const UCHAR *)src;
    for (ULONG i = 0; i < n; ++i) d[i] = s[i];
}

static inline void mem_zero(void *dst, ULONG n) {
    UCHAR *d = (UCHAR *)dst;
    for (ULONG i = 0; i < n; ++i) d[i] = 0;
}

/* ---- Diagnostic breadcrumb to HKLM\SYSTEM\CurrentControlSet\Services\op3touch\Parameters ---- */
static __attribute__((noinline, minsize)) void reg_log_value(const WCHAR *name, ULONG type, PVOID value, ULONG bytes) {
    UNICODE_STRING kpath, vname;
    OBJECT_ATTRIBUTES oa;
    HANDLE hk = 0;
    RtlInitUnicodeString(&kpath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\op3touch\\Parameters");
    mem_zero(&oa, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.ObjectName = &kpath;
    oa.Attributes = 0x00000240U; /* OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE */
    if (NT_SUCCESS(ZwCreateKey(&hk, 0x00020006U /* KEY_WRITE */, &oa, 0, 0, 0, 0))) {
        RtlInitUnicodeString(&vname, name);
        ZwSetValueKey(hk, &vname, 0, type, value, bytes);
        ZwFlushKey(hk);
        ZwClose(hk);
    }
}

static __attribute__((noinline, minsize)) void reg_log_dword(const WCHAR *name, ULONG val) {
    reg_log_value(name, 4 /* REG_DWORD */, &val, sizeof(val));
}

/* PnP is serialized and runs at PASSIVE_LEVEL. An explicit kernel handle with
 * SYNCHRONIZE is the primary lifetime guarantee. Object references, if available,
 * are an alternative wait path, never a precondition for stopping the worker. */
typedef struct { HANDLE volatile handle; PVOID object; } OP3_WORKER;
static __attribute__((noinline,minsize)) NTSTATUS op3_worker_start(OP3_WORKER *w, void (*entry)(PVOID), PVOID ctx) {
    if(w->handle || w->object)return STATUS_DEVICE_NOT_CONNECTED;
    OBJECT_ATTRIBUTES oa = {sizeof(oa),0,0,0x200U,0,0}; /* OBJ_KERNEL_HANDLE */
    HANDLE h=0;PVOID obj=0;
    NTSTATUS st=PsCreateSystemThread(&h,0x00100000U /* SYNCHRONIZE */, &oa,0,0,entry,ctx);
    if(!NT_SUCCESS(st))return st;
    __atomic_store_n(&w->handle,h,__ATOMIC_RELEASE);
    st=ObReferenceObjectByHandle(h,0x00100000U,0,0,&obj,0);
    if(NT_SUCCESS(st))w->object=obj;
    else reg_log_dword(L"WorkerRefRc",(ULONG)st); /* retain h and proceed */
    return STATUS_SUCCESS;
}
/* For both event and worker lifetime: wait only for exact STATUS_SUCCESS,
 * keep waiting if teardown cannot yet be proved; no callback or stack IRP left behind. */
static __attribute__((noinline,minsize)) void op3_wait_proven_object(PVOID obj,HANDLE h) {
    BOOLEAN logged=0;
    for(;;) {
        LONGLONG timeout=-20000000LL; /* 2s diagnostics, NOT a deadline to free memory */
        NTSTATUS st=obj?KeWaitForSingleObject(obj,0,0,0,&timeout):STATUS_DEVICE_NOT_CONNECTED;
        if(st!=STATUS_SUCCESS && h){timeout=-20000000LL;st=ZwWaitForSingleObject(h,0,&timeout);}
        if(st==STATUS_SUCCESS)return; /* timeout/abandoned/alerted/error is not proof */
        if(!logged){logged=1;reg_log_dword(L"LifetimeWaitRc",(ULONG)st);}
        timeout=-1000000LL;(void)KeDelayExecutionThread(0,0,&timeout); /* avoid spinning on errors */
    }
}
static __attribute__((noinline,minsize)) void op3_worker_join(OP3_WORKER *w) {
    HANDLE h=w->handle; PVOID obj=w->object;
    if(!h && !obj)return;
    op3_wait_proven_object(obj,h);
    if(obj)ObfDereferenceObject(obj);
    if(h) {
        NTSTATUS st=ZwClose(h);
        if(!NT_SUCCESS(st))reg_log_dword(L"WorkerCloseRc",(ULONG)st);
    }
    w->object=0;w->handle=0;
}
static inline void op3_wait_proven(KEVENT *ev) { op3_wait_proven_object(ev,0); }
/* Refuse to release callback context while unregister has not succeeded. */
static __attribute__((noinline,minsize)) void op3_unreg_power(PVOID *h) {
    BOOLEAN logged=0;
    while(*h){
        NTSTATUS st=PoUnregisterPowerSettingCallback(*h);
        if(st==STATUS_SUCCESS){*h=0;break;}
        if(!logged){logged=1;reg_log_dword(L"PowerUnregRc",(ULONG)st);}
        LONGLONG timeout=-1000000LL;(void)KeDelayExecutionThread(0,0,&timeout);
    }
}

/* ---- Sub-pixel HID logical coordinate space (4x = 0.25 px on 1080x1920 panel) ---- */
#define OP3_PANEL_WIDTH       1080U
#define OP3_PANEL_HEIGHT      1920U
#define OP3_SUBPIXEL_SCALE    4U
#define OP3_HID_WIDTH         (OP3_PANEL_WIDTH * OP3_SUBPIXEL_SCALE)   /* 4320 */
#define OP3_HID_HEIGHT        (OP3_PANEL_HEIGHT * OP3_SUBPIXEL_SCALE)  /* 7680 */
#define OP3_HID_MAX_X         (OP3_HID_WIDTH - 1U)                     /* 4319 = 0x10DF */
#define OP3_HID_MAX_Y         (OP3_HID_HEIGHT - 1U)                    /* 7679 = 0x1DFF */
#define OP3_SUBPIXEL2X_MAX_X  ((OP3_PANEL_WIDTH * 2U) - 1U)            /* 2159 = 0x086F */
#define OP3_SUBPIXEL2X_MAX_Y  ((OP3_PANEL_HEIGHT * 2U) - 1U)           /* 3839 = 0x0EFF */

/* ---- Proven W10M HID Multi-Touch Report Descriptor (4x sub-pixel 4320x7680, 5.5" AMOLED) ----
 * Report ID 1 (10 bytes): [id=1, flags(tip|inrange), contact_id, x_lo, x_hi, y_lo, y_hi, scan_lo, scan_hi, count]
 * Report ID 2 (2 bytes, Feature): [id=2, max_contacts=10]
 */
static const UCHAR g_report_desc[] = {
    0x05, 0x0D,         /* Usage Page (Digitizer) */
    0x09, 0x04,         /* Usage (Touch Screen) */
    0xA1, 0x01,         /* Collection (Application) */
    0x85, 0x01,         /*   Report ID (1) */
    0x09, 0x22,         /*   Usage (Finger) */
    0xA1, 0x02,         /*   Collection (Logical) */
    0x09, 0x42,         /*     Usage (Tip Switch) */
    0x09, 0x32,         /*     Usage (In Range) */
    0x15, 0x00,         /*     Logical Minimum (0) */
    0x25, 0x01,         /*     Logical Maximum (1) */
    0x75, 0x01,         /*     Report Size (1) */
    0x95, 0x02,         /*     Report Count (2) */
    0x81, 0x02,         /*     Input (Data, Var, Abs) */
    0x95, 0x06,         /*     Report Count (6) */
    0x81, 0x03,         /*     Input (Const) */
    0x09, 0x51,         /*     Usage (Contact Identifier) */
    0x25, 0x7F,         /*     Logical Maximum (127) */
    0x75, 0x08,         /*     Report Size (8) */
    0x95, 0x01,         /*     Report Count (1) */
    0x81, 0x02,         /*     Input (Data, Var, Abs) */
    0x05, 0x01,         /*     Usage Page (Generic Desktop) */
    0x75, 0x10,         /*     Report Size (16) */
    0x55, 0x0E,         /*     Unit Exponent (-2 -> 0.01 cm) */
    0x65, 0x11,         /*     Unit (cm) */
    0x09, 0x30,         /*     Usage (X) */
    0x26, (UCHAR)(OP3_HID_MAX_X & 0xFFU), (UCHAR)(OP3_HID_MAX_X >> 8), /* Logical Maximum (4319) */
    0x35, 0x00,         /*     Physical Minimum (0) */
    0x46, 0xAD, 0x02,   /*     Physical Maximum (685 = 6.85 cm) */
    0x81, 0x02,         /*     Input (Data, Var, Abs) */
    0x09, 0x31,         /*     Usage (Y) */
    0x26, (UCHAR)(OP3_HID_MAX_Y & 0xFFU), (UCHAR)(OP3_HID_MAX_Y >> 8), /* Logical Maximum (7679) */
    0x46, 0xC2, 0x04,   /*     Physical Maximum (1218 = 12.18 cm) */
    0x81, 0x02,         /*     Input (Data, Var, Abs) */
    0xC0,               /*   End Collection */
    0x05, 0x0D,         /*   Usage Page (Digitizer) */
    0x55, 0x0C,         /*   Unit Exponent (-4 -> 100 us) */
    0x66, 0x01, 0x10,   /*   Unit (Seconds) */
    0x35, 0x00,         /*   Physical Minimum (0) */
    0x47, 0xFF, 0xFF, 0x00, 0x00, /* Physical Maximum (65535) */
    0x15, 0x00,         /*   Logical Minimum (0) */
    0x27, 0xFF, 0xFF, 0x00, 0x00, /* Logical Maximum (65535) */
    0x75, 0x10,         /*   Report Size (16) */
    0x95, 0x01,         /*   Report Count (1) */
    0x09, 0x56,         /*   Usage (Scan Time) */
    0x81, 0x02,         /*   Input (Data, Var, Abs) */
    0x55, 0x00,         /*   Unit Exponent (0) */
    0x65, 0x00,         /*   Unit (None) */
    0x35, 0x00,         /*   Physical Minimum (0) */
    0x45, 0x00,         /*   Physical Maximum (0) */
    0x09, 0x54,         /*   Usage (Contact Count) */
    0x25, 0x7F,         /*   Logical Maximum (127) */
    0x75, 0x08,         /*   Report Size (8) */
    0x95, 0x01,         /*   Report Count (1) */
    0x81, 0x02,         /*   Input (Data, Var, Abs) */
    0x85, 0x02,         /*   Report ID (2) */
    0x09, 0x55,         /*   Usage (Contact Count Maximum) */
    0x25, 0x0A,         /*   Logical Maximum (10) */
    0xB1, 0x02,         /*   Feature (Data, Var, Abs) */
    0xC0,               /* End Collection */
};

/* Optional collection for the S1302. Match the Windows Mobile HID button
 * usages and the length of the existing digitizer input report. */
static const UCHAR g_key_report_desc[] = {
    0x55, 0x00, 0x65, 0x00,             /* Reset Unit Exponent & Unit from touch descriptor */
    0x35, 0x00, 0x45, 0x00,             /* Reset Physical Min/Max */
    0x05, 0x01, 0x09, 0x0D, 0xA1, 0x01, /* Generic Desktop, Portable Device Control */
    0x85, 0x03,                         /* Report ID 3 */
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01,
    0x05, 0x0C, 0x0A, 0x21, 0x02, 0x81, 0x02, /* AC Search */
    0x0A, 0x24, 0x02, 0x81, 0x02,              /* AC Back */
    0x05, 0x07, 0x09, 0xE3, 0x81, 0x02,       /* Keyboard Left GUI */
    0x95, 0x45, 0x81, 0x03,                    /* Padding to nine payload bytes */
    0x85, 0x04, 0x95, 0x01,                    /* Report ID 4, enable mask */
    0x05, 0x0C, 0x0A, 0x21, 0x02, 0xB1, 0x02,
    0x0A, 0x24, 0x02, 0xB1, 0x02,
    0x05, 0x07, 0x09, 0xE3, 0xB1, 0x02,
    0x95, 0x05, 0xB1, 0x03,
    0xC0
};


/* ---- Shared QUP I2C and Synaptics RMI4 ---- */
#define QUP_PHYS_DEFAULT  0x075BA000ULL
#define TLMM_PHYS_DEFAULT 0x0108D000ULL /* TLMM GPIO125 = 0x01010000 + 125*0x1000 */
#define KEY_QUP_PHYS      0x075B6000ULL
#define KEY_TLMM_PHYS     0x01094000ULL /* GPIO132 */
#define FPC_TLMM_PHYS     0x0106F000ULL /* GPIO95 (0x01010000 + 95*0x1000) */
#define TFA_QUP_PHYS      0x07577000ULL /* BLSP1 QUP3 (NXP TFA9890 @ 0x36) */
#define TLMM_BASE_PHYS    0x01010000ULL
#define TFA_ADDR          0x36U
#define FPC_WAKE_SETUP    0x0CU
#define GCC_PHYS          0x00300000ULL
#define GCC_SIZE          0x00054000U
#define GCC_BLSP1_AHB_CBCR            0x17004U
#define GCC_BLSP1_QUP1_SPI_CBCR       0x19004U
#define GCC_BLSP1_QUP1_SPI_CMD_RCGR   0x1900CU
#define GCC_BLSP1_QUP3_I2C_CBCR       0x1D008U
#define GCC_BLSP1_QUP3_I2C_CMD_RCGR   0x1D020U
#define GCC_BLSP2_AHB_CBCR            0x25004U
#define GCC_BLSP2_QUP2_I2C_CBCR       0x28008U
#define GCC_BLSP2_QUP2_I2C_CMD_RCGR   0x28020U
#define GCC_BLSP2_QUP6_I2C_CBCR       0x30008U
#define GCC_BLSP2_QUP6_I2C_CMD_RCGR   0x30020U
#define GCC_BRANCH_ENA_VOTE           0x52004U /* bit 15 = BLSP2 AHB, bit 17 = BLSP1 AHB */
#define TS_ADDR           0x20U

#define QUP_CONFIG          0x000U
#define QUP_STATE           0x004U
#define QUP_IO_MODE         0x008U
#define QUP_SW_RESET        0x00CU
#define QUP_OPERATIONAL     0x018U
#define QUP_ERROR_FLAGS_EN  0x020U
#define QUP_OPERATIONAL_MASK 0x028U
#define QUP_OUT_FIFO        0x110U
#define QUP_MX_WRITE_CNT    0x150U
#define QUP_MX_READ_CNT     0x208U
#define QUP_IN_FIFO         0x218U
#define QUP_I2C_CLK_CTL     0x400U
#define QUP_I2C_STATUS      0x404U
#define QUP_I2C_MASTER_GEN  0x408U

#define QUP_STATE_VALID     (1U << 2)
#define QUP_RUN             1U
#define QUP_PAUSE           3U
#define QUP_REPACK_EN       ((1U << 15) | (1U << 14))
#define OUT_NOT_EMPTY       (1U << 4)
#define IN_NOT_EMPTY        (1U << 5)
#define TAG_START           (1U << 8)
#define TAG_DATA            (2U << 8)
#define TAG_STOP            (3U << 8)
#define TAG_REC             (4U << 8)
#define I2C_STATUS_ERRMASK  0x038000FCU

#define MAX_FINGERS           10U
#define QUEUE_SLOTS           32U
#define PENDING_IRP_SLOTS     8U
#define REPORT_BYTES          10U
#define LOW_REALTIME_PRIORITY 16
#define IO_MOUSE_INCREMENT    6

/* Synaptics RMI4 F01 / F12 control constants (verified against OP3 synaptics_driver_s3320.c & DSX 2.6) */
#define RMI_F01_CTRL0_NOSLEEP_ON      0x04U
#define RMI_F01_CTRL0_CONFIGURED      0x80U
#define RMI_F01_CTRL0_ACTIVE          (RMI_F01_CTRL0_CONFIGURED | RMI_F01_CTRL0_NOSLEEP_ON)
#define RMI_F12_REPORT_MODE_MASK      0x07U /* 0 = continuous, 1 = reduced/deadband, 2 = wakeup gesture */

#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#include "op3_btn_backlight.inc.c"
#pragma clang attribute pop
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#include "op3_usb_vbus_pmi.inc.c"
#pragma clang attribute pop
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#include "op3_tristate_slider_pmi.inc.c"
#pragma clang attribute pop
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#include "op3_spb_s1302.inc.c"
#pragma clang attribute pop


typedef struct {
    UCHAR  down;
    USHORT x;
    USHORT y;
} FINGER_STATE;

typedef struct {
    DEVICE_OBJECT *fdo;
    volatile ULONG *qup;
    volatile ULONG *tlmm125;
    volatile ULONG *gcc;
    ULONG           qup_size;
    ULONG           tlmm_size;
    ULONG           clk_heals;
    BOOLEAN         zoom_footer;
    volatile ULONG *key_qup;
    const volatile ULONG *key_irq;
    ULONG           key_qup_size;
    volatile ULONG  key_enable;
    UCHAR           key_f01_ctrl, key_f01_data;
    UCHAR           key_last, key_errors, key_seen;
    UCHAR           s1302_keys;
    BOOLEAN         key_retry;
    BOOLEAN         nav_hid_enabled;
    BOOLEAN         key_use_spb;
    UCHAR           key_spb_errors;
    ULONG           key_reports;

    /* FPC1020 center Home button (via QcTrEE fpctzapp.mbn + GPIO95 IRQ) */
    const volatile ULONG *fpc_irq;
    PVOID           fpc_fo;
    DEVICE_OBJECT  *fpc_dev;
    PVOID           fpc_bio_cb_obj;      /* \Callback\Op3FpcBioActive */
    PVOID           fpc_bio_cb_reg;      /* ExRegisterCallback handle */
    volatile ULONG  fpc_bio_active;      /* 1 while op3fpcwbdi.sys owns FPC sensor */
    volatile ULONGLONG fpc_bio_cooldown_until; /* 1.5 s post-bio Home cooldown */
    ULONG           fpc_bio_suppress_count;
    ULONG           fpc_state;      /* 0=init, 1=armed, 3=disabled */
    ULONG           fpc_tick;
    ULONG           fpc_tries;
    ULONG           fpc_home_count;
    ULONG           fpc_rearm_count;
    ULONG           fpc_irq_seen;
    volatile ULONG  fpc_home_pending;
    ULONGLONG       fpc_home_release_at;
    ULONG           fpc_buf[32];    /* NonPagedPool 128B req+resp for QcTrEE */
    UCHAR           fpc_down;
    BOOLEAN         fpc_irq_ready;
    UCHAR           fpc_internal;

    /* NXP TFA9890 bottom loudspeaker amp (BLSP1 QUP3 @ 0x36 + QUAT_MI2S_RX) */
    volatile ULONG *tfa_qup;
    ULONG           tfa_ok;
    ULONG           tfa_tick;
    ULONG           tfa_clks_seen;
    ULONG           tfa_amps_seen;
    ULONG           tfa_last_status;
    ULONG           tfa_peak_status;
    ULONG           tfa_log_changes;
    ULONG           tfa_heals;
    USHORT          tfa_i2s_target;
    USHORT          tfa_sys_target;

    /* RMI4 page 0 discovered bases (verified S3718AR defaults as fallback) */
    UCHAR  f01_query, f01_ctrl, f01_data;
    UCHAR  f12_query, f12_ctrl, f12_data;
    UCHAR  f12_data1_off, f12_data15_off, f12_has_data15;
    UCHAR  f12_ctrl8_off, f12_has_ctrl8, f12_ctrl8_size;
    UCHAR  f12_ctrl20_off, f12_has_ctrl20;
    USHORT sensor_max_x, sensor_max_y;
    ULONG  ctrl8_orig, ctrl8_readback;

    /* Touch state & HID report ring */
    KSPIN_LOCK   lock;
    IRP         *pending_irps[PENDING_IRP_SLOTS];
    ULONG        pending_head, pending_tail;
    ULONG        pending_outstanding;
    KEVENT       pending_drained;
    UCHAR        ring[QUEUE_SLOTS][REPORT_BYTES];
    ULONG        ring_head, ring_tail;
    FINGER_STATE prev[MAX_FINGERS];
    BOOLEAN      touch_retry;
    BOOLEAN      scan_time_valid;
    USHORT       last_scan_time;
    USHORT       retry_scan_time;
    USHORT       pad_touch;
    USHORT       touch_min_x, touch_min_y, touch_max_x, touch_max_y;
    ULONG        touch_frames, touch_moves, touch_lifts;
    ULONG        touch_edges, touch_peak, touch_deferrals;
    ULONG        touch_logged_frames;

    /* Polling threads & display-off power gating */
    KEVENT  stop_event;
    KEVENT  disp_event;          /* NotificationEvent: signaled while display_on != 0 */
    PVOID   disp_cb_handle;      /* PoRegisterPowerSettingCallback(GUID_CONSOLE_DISPLAY_STATE) */
    OP3_WORKER touch_worker;
    OP3_WORKER fpc_worker;
    volatile ULONG stop_flag;
    volatile ULONG display_on;   /* 1 = On/Dimmed, 0 = Off */
    ULONG   disp_sleep_count;
    ULONG   disp_wake_count;

    /* Capacitive navigation button backlight (PMI8994 MPP4, SPMI PPID 0x02A3) */
    OP3_BTN_LED btn_led;
    /* Dynamic USBIN VBUS tracking (PMI8994 usb-chgpth PPID 0x0213, read-only SPMI observer) */
    OP3_USB_VBUS_CTX usb_vbus;
    /* Tri-state alert slider (PM8994 GPIO 6/4/5, SPMI observer -> ringer profile) */
    OP3_TRISTATE_SLIDER_CTX slider;
    ULONG slider_applied, slider_target, slider_tries;

    volatile ULONG key_pulse;    /* set by the touch thread at a key press */
    PVOID          motor_file;   /* held while a pulse runs */
    DEVICE_OBJECT *motor_dev;
    ULONGLONG      motor_since;
    /* Stage-2 SpbCx (\_SB.I2C8) S1302 client for NFC + capacitive nav key coexistence */
    OP3_SPB_S1302_CTX       s1302_spb;

    /* Diagnostics */
    ULONG ioctl_mask;
    ULONG irq_count;
    ULONG ts_gpio87_cfg;
    ULONG ts_gpio88_cfg;
    ULONG ts_gpio125_cfg;
    ULONG ts_pin_heals;
    ULONG ts_wake_logged;
    ULONGLONG       fpc_stuck_since;     /* finger line high, but not from a press we can use */
    ULONGLONG       fpc_quiet_until;     /* a finger still resting there is not a press */
    ULONG           fpc_recover_count;
    ULONG           fpc_retries;
    ULONGLONG       disp_on_at;
} OP3_DEV_EXT;

static inline ULONG qrd(volatile ULONG *qup, ULONG off) {
    return qup[off >> 2];
}
static inline void qwr(volatile ULONG *qup, ULONG off, ULONG val) {
    qup[off >> 2] = val;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void op3_ensure_gcc_branch(volatile ULONG *gcc, ULONG cbcr_off, ULONG rcgr_off) {
    ULONG v = qrd(gcc, cbcr_off);
    if ((v & 1U) == 0U || (v & 0x80000000U) != 0U) {
        if (rcgr_off) {
            /* Ensure XO root clock is running if qcpep gated the RCG. */
            if ((qrd(gcc, rcgr_off) & 0x80000000U) != 0U) {
                qwr(gcc, rcgr_off + 4U, 0U);
                qwr(gcc, rcgr_off, qrd(gcc, rcgr_off) | 1U);
                for (ULONG i = 0; i < 2000U && (qrd(gcc, rcgr_off) & 1U); ++i) {
                    KeStallExecutionProcessor(1U);
                }
            }
        }
        qwr(gcc, cbcr_off, v | 1U);
        for (ULONG i = 0; i < 2000U && (qrd(gcc, cbcr_off) & 0x80000000U); ++i) {
            KeStallExecutionProcessor(1U);
        }
    }
}

static __attribute__((noinline,minsize)) void op3_ensure_blsp_clocks(OP3_DEV_EXT *d, BOOLEAN need_blsp1) {
    volatile ULONG *gcc = d->gcc;
    if (!gcc) return;
    BOOLEAN want_blsp1 = need_blsp1 || (d->fpc_irq != 0) || (d->tfa_qup != 0);
    ULONG want = want_blsp1 ? ((1U << 15) | (1U << 17)) : (1U << 15);
    BOOLEAN healed = 0;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    ULONG vote = qrd(gcc, GCC_BRANCH_ENA_VOTE);
    if ((vote & want) != want) {
        qwr(gcc, GCC_BRANCH_ENA_VOTE, vote | want);
        healed = 1;
    }
    if ((qrd(gcc, GCC_BLSP2_AHB_CBCR) & 0x80000000U) != 0U) {
        for (ULONG i = 0; i < 2000U && (qrd(gcc, GCC_BLSP2_AHB_CBCR) & 0x80000000U); ++i) {
            KeStallExecutionProcessor(1U);
        }
        healed = 1;
    }
    if ((qrd(gcc, GCC_BLSP2_QUP6_I2C_CBCR) & 0x80000001U) != 1U) {
        op3_ensure_gcc_branch(gcc, GCC_BLSP2_QUP6_I2C_CBCR, GCC_BLSP2_QUP6_I2C_CMD_RCGR);
        healed = 1;
    }
    if (d->key_qup && (qrd(gcc, GCC_BLSP2_QUP2_I2C_CBCR) & 0x80000001U) != 1U) {
        op3_ensure_gcc_branch(gcc, GCC_BLSP2_QUP2_I2C_CBCR, GCC_BLSP2_QUP2_I2C_CMD_RCGR);
        healed = 1;
    }
    if (want_blsp1) {
        if ((qrd(gcc, GCC_BLSP1_AHB_CBCR) & 0x80000000U) != 0U) {
            for (ULONG i = 0; i < 2000U && (qrd(gcc, GCC_BLSP1_AHB_CBCR) & 0x80000000U); ++i) {
                KeStallExecutionProcessor(1U);
            }
            healed = 1;
        }
        if ((need_blsp1 || d->fpc_irq) &&
            (qrd(gcc, GCC_BLSP1_QUP1_SPI_CBCR) & 0x80000001U) != 1U) {
            op3_ensure_gcc_branch(gcc, GCC_BLSP1_QUP1_SPI_CBCR, GCC_BLSP1_QUP1_SPI_CMD_RCGR);
            healed = 1;
        }
        if (d->tfa_qup && (qrd(gcc, GCC_BLSP1_QUP3_I2C_CBCR) & 0x80000001U) != 1U) {
            op3_ensure_gcc_branch(gcc, GCC_BLSP1_QUP3_I2C_CBCR, GCC_BLSP1_QUP3_I2C_CMD_RCGR);
            healed = 1;
        }
    }
    KeReleaseSpinLock(&d->lock, old_irql);
    if (healed) {
        d->clk_heals++;
        if (d->clk_heals == 1U || (d->clk_heals & 15U) == 0U) {
            reg_log_dword(L"ClkHeals", d->clk_heals);
        }
    }
}

static int qup_wait_bits(volatile ULONG *qup, ULONG off, ULONG mask, ULONG want, ULONG loops) {
    for (ULONG i = 0; i < loops; ++i) {
        if ((qrd(qup, off) & mask) == want) return 0;
        KeStallExecutionProcessor(10);
    }
    return -1;
}

static int qup_state(volatile ULONG *qup, ULONG s) {
    if (qup_wait_bits(qup, QUP_STATE, QUP_STATE_VALID, QUP_STATE_VALID, 1000) != 0) return -1;
    qwr(qup, QUP_STATE, s);
    return qup_wait_bits(qup, QUP_STATE, QUP_STATE_VALID | 3U, QUP_STATE_VALID | s, 1000);
}

#define QUP_I2C_CLK_100KHZ  ((3U << 8) | 93U) /* 19.2 MHz -> 100 kHz */
#define QUP_I2C_CLK_400KHZ  ((3U << 8) | 21U) /* 19.2 MHz -> 400 kHz (OP3 DTB S3718) */

static int qup_init_rate(volatile ULONG *qup, ULONG clk_ctl) {
    qwr(qup, QUP_SW_RESET, 1U);
    if (qup_wait_bits(qup, QUP_STATE, QUP_STATE_VALID, QUP_STATE_VALID, 1000) != 0) return -1;
    qwr(qup, QUP_CONFIG, (2U << 8) | 15U);
    qwr(qup, QUP_IO_MODE, QUP_REPACK_EN);
    qwr(qup, QUP_OPERATIONAL_MASK, 0U);
    qwr(qup, QUP_ERROR_FLAGS_EN, 0U);
    qwr(qup, QUP_I2C_MASTER_GEN, 0U);
    qwr(qup, QUP_I2C_CLK_CTL, clk_ctl);
    return 0;
}

static int qup_init(volatile ULONG *qup) {
    return qup_init_rate(qup, QUP_I2C_CLK_100KHZ);
}

static int qup_i2c_write_addr(volatile ULONG *qup, UCHAR addr, const UCHAR *buf, ULONG len) {
    if (len == 0U || len > 23U) return -1;
    if (qup_state(qup, 0U) != 0) return -1;
    qwr(qup, QUP_IO_MODE, QUP_REPACK_EN);
    qwr(qup, QUP_MX_WRITE_CNT, len + 1U);
    if (qup_state(qup, QUP_RUN) != 0 || qup_state(qup, QUP_PAUSE) != 0) return -1;
    ULONG words[24];
    ULONG n = 0;
    words[n++] = TAG_START | ((ULONG)addr << 1);
    for (ULONG i = 0; i < len; ++i) {
        words[n++] = ((i + 1U == len) ? TAG_STOP : TAG_DATA) | buf[i];
    }
    for (ULONG i = 0; i < n; i += 2U) {
        ULONG v = words[i] | ((i + 1U < n) ? (words[i + 1U] << 16) : 0U);
        qwr(qup, QUP_OUT_FIFO, v);
    }
    if (qup_state(qup, QUP_RUN) != 0) return -1;
    if (qup_wait_bits(qup, QUP_OPERATIONAL, OUT_NOT_EMPTY, 0U, 3000) != 0) return -1;
    ULONG fast = (qrd(qup, QUP_I2C_CLK_CTL) & 0xFFU) < 40U;
    KeStallExecutionProcessor(fast ? 30U : 250U);
    if (qrd(qup, QUP_I2C_STATUS) & I2C_STATUS_ERRMASK) return -2;
    return 0;
}

static int qup_i2c_read_addr(volatile ULONG *qup, UCHAR addr, UCHAR *buf, ULONG len) {
    if (qup_state(qup, 0U) != 0) return -1;
    qwr(qup, QUP_IO_MODE, QUP_REPACK_EN);
    qwr(qup, QUP_MX_READ_CNT, len);
    if (qup_state(qup, QUP_RUN) != 0 || qup_state(qup, QUP_PAUSE) != 0) return -1;
    qwr(qup, QUP_OUT_FIFO, ((TAG_REC | len) << 16) | TAG_START | ((ULONG)addr << 1) | 1U);
    if (qup_state(qup, QUP_RUN) != 0) return -1;
    ULONG fast = (qrd(qup, QUP_I2C_CLK_CTL) & 0xFFU) < 40U;
    ULONG wait_us = fast ? 2U : 10U;
    ULONG max_iters = fast ? 15000U : 3000U;
    ULONG pos = 0, v = 0;
    while (pos < len) {
        if ((pos & 1U) == 0U) {
            int ok = 0;
            for (ULONG t = 0; t < max_iters; ++t) {
                if (qrd(qup, QUP_OPERATIONAL) & IN_NOT_EMPTY) { ok = 1; break; }
                if (qrd(qup, QUP_I2C_STATUS) & I2C_STATUS_ERRMASK) return -2;
                KeStallExecutionProcessor(wait_us);
            }
            if (!ok) return -3;
            v = qrd(qup, QUP_IN_FIFO);
            buf[pos++] = (UCHAR)v;
        } else {
            buf[pos++] = (UCHAR)(v >> 16);
        }
    }
    return 0;
}

static int qup_i2c_write(volatile ULONG *qup, const UCHAR *buf, ULONG len) {
    return qup_i2c_write_addr(qup, TS_ADDR, buf, len);
}

static int qup_i2c_read(volatile ULONG *qup, UCHAR *buf, ULONG len) {
    return qup_i2c_read_addr(qup, TS_ADDR, buf, len);
}

/* ---- NXP TFA9890 bottom loudspeaker amp (BLSP1 QUP3 @ 0x36, QUAT_MI2S_RX) ---- */
static ULONG op3_tlmm_config_pin(ULONG gpio, ULONG cfg, BOOLEAN set_out, ULONG out_val) {
    volatile ULONG *pin = (volatile ULONG *)MmMapIoSpaceEx(
        TLMM_BASE_PHYS + ((ULONGLONG)gpio << 12), 0x1000U, PAGE_READWRITE_NOCACHE);
    if (!pin) return 0xFFFFFFFFU;
    ULONG prev = pin[0];
    if (set_out) {
        pin[1] = out_val ? 2U : 0U;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    pin[0] = cfg;
    __asm__ volatile("dsb sy" ::: "memory");
    MmUnmapIoSpace((PVOID)pin, 0x1000U);
    return prev;
}

static ULONG op3_tlmm_read_pin(ULONG gpio) {
    volatile ULONG *pin = (volatile ULONG *)MmMapIoSpaceEx(
        TLMM_BASE_PHYS + ((ULONGLONG)gpio << 12), 0x1000U, PAGE_READWRITE_NOCACHE);
    if (!pin) return 0xFFFFFFFFU;
    ULONG cur = pin[0];
    MmUnmapIoSpace((PVOID)pin, 0x1000U);
    return cur;
}

static void op3_heal_touch_pins(OP3_DEV_EXT *d) {
    if (d->ts_gpio87_cfg != 0U && d->ts_gpio87_cfg != 0xFFFFFFFFU) {
        if (op3_tlmm_read_pin(87U) != d->ts_gpio87_cfg) {
            (void)op3_tlmm_config_pin(87U, d->ts_gpio87_cfg, 0, 0);
            d->ts_pin_heals++;
        }
    }
    if (d->ts_gpio88_cfg != 0U && d->ts_gpio88_cfg != 0xFFFFFFFFU) {
        if (op3_tlmm_read_pin(88U) != d->ts_gpio88_cfg) {
            (void)op3_tlmm_config_pin(88U, d->ts_gpio88_cfg, 0, 0);
            d->ts_pin_heals++;
        }
    }
    if (d->tlmm125 && d->ts_gpio125_cfg != 0U && d->ts_gpio125_cfg != 0xFFFFFFFFU) {
        if (d->tlmm125[0] != d->ts_gpio125_cfg) {
            d->tlmm125[0] = d->ts_gpio125_cfg;
            __asm__ volatile("dsb sy" ::: "memory");
            d->ts_pin_heals++;
        }
    }
}

static void op3_tfa_config_mi2s_pins(BOOLEAN log_before) {
    ULONG prev58 = op3_tlmm_config_pin(58U, 0xC4U, 0, 0); /* QUAT_MI2S_SCK  (FUNC=1, 8mA) */
    (void)op3_tlmm_config_pin(59U, 0xC4U, 0, 0);         /* QUAT_MI2S_WS   (FUNC=1, 8mA) */
    (void)op3_tlmm_config_pin(60U, 0xC4U, 0, 0);         /* QUAT_MI2S_D0   (FUNC=1, 8mA) */
    (void)op3_tlmm_config_pin(61U, 0xC4U, 0, 0);         /* QUAT_MI2S_D1   (FUNC=1, 8mA) */
    (void)op3_tlmm_config_pin(47U, 0x0CU, 0, 0);         /* BLSP1_I2C3_SDA (FUNC=3, 2mA) */
    (void)op3_tlmm_config_pin(48U, 0x0CU, 0, 0);         /* BLSP1_I2C3_SCL (FUNC=3, 2mA) */
    if (log_before) {
        reg_log_dword(L"TfaGpio58Before", prev58);
    }
}

static int tfa_write_reg(volatile ULONG *qup, UCHAR reg, USHORT val) {
    UCHAR b[3] = { reg, (UCHAR)(val >> 8), (UCHAR)(val & 0xFFU) };
    return qup_i2c_write_addr(qup, TFA_ADDR, b, 3U);
}

static int tfa_read_reg(volatile ULONG *qup, UCHAR reg, USHORT *val) {
    UCHAR b[2] = { 0, 0 };
    if (qup_i2c_write_addr(qup, TFA_ADDR, &reg, 1U) != 0) return -1;
    if (qup_i2c_read_addr(qup, TFA_ADDR, b, 2U) != 0) return -2;
    *val = (USHORT)(((USHORT)b[0] << 8) | b[1]);
    return 0;
}

static __attribute__((minsize)) void op3_tfa_init(OP3_DEV_EXT *d) {
    d->tfa_ok = 0;
    d->tfa_tick = 0;
    d->tfa_clks_seen = 0;
    d->tfa_amps_seen = 0;
    d->tfa_last_status = 0xFFFFFFFFU;
    d->tfa_peak_status = 0;
    d->tfa_log_changes = 0;
    d->tfa_heals = 0;
    d->tfa_i2s_target = 0x801BU;
    d->tfa_sys_target = 0xC228U;

    op3_tfa_config_mi2s_pins(0);
    /* Active-high reset pulse on GPIO 16 (as OP3 kernel tfa98xx.c) */
    (void)op3_tlmm_config_pin(16U, (1U << 9), 1, 1);
    KeStallExecutionProcessor(2000U);
    (void)op3_tlmm_config_pin(16U, (1U << 9), 1, 0);
    KeStallExecutionProcessor(5000U);

    d->tfa_qup = (volatile ULONG *)MmMapIoSpaceEx(TFA_QUP_PHYS, 0x1000U, PAGE_READWRITE_NOCACHE);
    if (!d->tfa_qup) {
        reg_log_dword(L"TfaInitRc", 0xEE01U);
        return;
    }
    op3_ensure_blsp_clocks(d, 1);
    if (qup_init(d->tfa_qup) != 0) {
        reg_log_dword(L"TfaInitRc", 0xEE02U);
        return;
    }

    /* Dummy read to wake I2C clock, then read REVISIONNUMBER (as mainline tfa989x.c) */
    USHORT rev = 0;
    (void)tfa_read_reg(d->tfa_qup, 0x03U, &rev);
    int rc = tfa_read_reg(d->tfa_qup, 0x03U, &rev);
    reg_log_dword(L"TfaRev", rc == 0 ? (ULONG)rev : (ULONG)(0xEE10U | (ULONG)(-rc)));
    if (rc != 0) {
        reg_log_dword(L"TfaInitRc", 0xEE03U);
        return;
    }

    /* Soft reset all I2C registers to POR defaults */
    if (tfa_write_reg(d->tfa_qup, 0x09U, 0x0002U) != 0) {
        reg_log_dword(L"TfaInitRc", 0xEE04U);
        return;
    }
    KeStallExecutionProcessor(2000U);

    /* Mainline Linux sound/soc/codecs/tfa989x.c: tfa9890_init() */
    USHORT r59 = 0;
    (void)tfa_write_reg(d->tfa_qup, 0x40U, 0x5A6BU);
    if (tfa_read_reg(d->tfa_qup, 0x59U, &r59) == 0) {
        (void)tfa_write_reg(d->tfa_qup, 0x59U, (USHORT)(r59 | 0x0003U));
    }
    (void)tfa_write_reg(d->tfa_qup, 0x40U, 0x0000U);
    rc = tfa_write_reg(d->tfa_qup, 0x47U /* CURRENTSENSE2 */, 0x7BE1U);

    /* Read POR defaults and apply Run 79 hardware-verified switching configuration:
     * 1) 0x04 I2SREG = 0x801B: I2SSR=8 (48 kHz), I2SDOE=0, CHSA=0 (Left direct to amp), CHS12=3 (L+R), I2SF=3 (I2S)
     * 2) 0x06 AUDIO_CTR = 0x001F: VOL=0x00 (0 dB), CFSM=0 (unmuted)
     * 3) 0x0A I2S_SEL_REG: DCFG=0 (DCDC comp off), SPKR=3 (8 ohm)
     * 4) 0x09 SYS_CTRL = 0xC228: IPLL=1 (lock PLL to WS 48kHz), SBSL=1, AMPE=1, DCA=0 (follower), CFE=0, AMPC=0, PWDN=0
     *    (Hardware-verified in Run 79 to reach STATUSREG=0xD85F: AREFS=1, AMPS=1, SWS=1, CLKS=1, PLLS=1, NOCLK=0!)
     */
    USHORT por_i2s = 0x888BU, por_vol = 0x001FU, por_sel = 0x3EC3U, por_sys = 0x824DU;
    (void)tfa_read_reg(d->tfa_qup, 0x04U, &por_i2s);
    (void)tfa_read_reg(d->tfa_qup, 0x06U, &por_vol);
    (void)tfa_read_reg(d->tfa_qup, 0x0AU, &por_sel);
    (void)tfa_read_reg(d->tfa_qup, 0x09U, &por_sys);
    reg_log_dword(L"TfaPorI2s", por_i2s);
    reg_log_dword(L"TfaPorVol", por_vol);
    reg_log_dword(L"TfaPorSel", por_sel);
    reg_log_dword(L"TfaPorSys", por_sys);

    d->tfa_i2s_target = (USHORT)((por_i2s & ~0xF8D8U) | 0x8018U);
    USHORT sel_target = (USHORT)((por_sel & ~0x7E00U) | 0x0600U);
    d->tfa_sys_target = (USHORT)((por_sys & ~0x4077U) | 0x4028U); /* 0xC228 */

    if (rc == 0) rc = tfa_write_reg(d->tfa_qup, 0x04U, d->tfa_i2s_target);
    if (rc == 0) rc = tfa_write_reg(d->tfa_qup, 0x06U, 0x001FU);
    if (rc == 0) rc = tfa_write_reg(d->tfa_qup, 0x0AU, sel_target);
    if (rc == 0) rc = tfa_write_reg(d->tfa_qup, 0x09U, d->tfa_sys_target);

    USHORT st = 0, sys = 0;
    (void)tfa_read_reg(d->tfa_qup, 0x00U, &st);
    (void)tfa_read_reg(d->tfa_qup, 0x09U, &sys);
    reg_log_dword(L"TfaInitRc", (ULONG)rc);
    reg_log_dword(L"TfaI2sTarget", d->tfa_i2s_target);
    reg_log_dword(L"TfaSysTarget", d->tfa_sys_target);
    reg_log_dword(L"TfaInitStatus", st);
    reg_log_dword(L"TfaInitSys", sys);
    if (rc == 0) {
        d->tfa_ok = 1U;
        d->tfa_last_status = st;
    }
}

static void op3_tfa_poll(OP3_DEV_EXT *d) {
    if (!d->tfa_ok || !d->tfa_qup) return;
    d->tfa_tick++;
    /* Re-assert MI2S/I2C3 TLMM mux at ~15 s and ~35 s in case qcgpio reset pins */
    if (d->tfa_tick == 1875U || d->tfa_tick == 4375U) {
        op3_tfa_config_mi2s_pins(d->tfa_tick == 1875U);
    }
    if ((d->tfa_tick & 3U) != 0U) return; /* ~32 ms cadence for fast amp lock on sound start */

    op3_ensure_blsp_clocks(d, 1);
    USHORT st = 0, sys = 0;
    if (tfa_read_reg(d->tfa_qup, 0x00U, &st) != 0) {
        (void)qup_init(d->tfa_qup);
        if (tfa_read_reg(d->tfa_qup, 0x00U, &st) != 0) return;
    }
    if (tfa_read_reg(d->tfa_qup, 0x09U, &sys) == 0 && sys != d->tfa_sys_target) {
        (void)tfa_write_reg(d->tfa_qup, 0x04U, d->tfa_i2s_target);
        (void)tfa_write_reg(d->tfa_qup, 0x06U, 0x001FU);
        (void)tfa_write_reg(d->tfa_qup, 0x09U, d->tfa_sys_target);
        (void)tfa_read_reg(d->tfa_qup, 0x09U, &sys);
    }

    /* Whenever QUAT_MI2S clocks arrive (NOCLK == 0) and amp isn't switching (AMPS==0 || SWS==0),
     * run the proven Run 79 PWDN 1->0 -> AMPE=1 power-up sequence with 0xC228 to hit 0xD85F immediately! */
    if ((st & 0x0200U) == 0U && (st & 0x5000U) != 0x5000U) {
        USHORT cand = d->tfa_sys_target;
        (void)tfa_write_reg(d->tfa_qup, 0x09U, (USHORT)((cand & ~0x0008U) | 0x0001U)); /* PWDN=1, AMPE=0 */
        KeStallExecutionProcessor(1500U);
        (void)tfa_write_reg(d->tfa_qup, 0x09U, (USHORT)(cand & ~0x0009U));            /* PWDN=0, AMPE=0 */
        KeStallExecutionProcessor(2500U);
        (void)tfa_write_reg(d->tfa_qup, 0x09U, cand);                                /* PWDN=0, AMPE=1 */
        KeStallExecutionProcessor(6000U);
        (void)tfa_read_reg(d->tfa_qup, 0x00U, &st);
        d->tfa_heals++;
        if (d->tfa_heals <= 6U) {
            reg_log_dword(L"TfaHeals", d->tfa_heals);
            reg_log_dword(L"TfaHealStatus", st);
        }
    }
    /* Track real I2S lock / Class-D switching: AMPS(0x4000) | SWS(0x1000) | PLLS(0x0002) */
    if ((st & 0x5002U) != 0U) {
        d->tfa_clks_seen++;
        if ((st & 0x5200U) == 0x5000U) {
            d->tfa_amps_seen++;
            if (d->tfa_amps_seen == 1U) {
                USHORT cur_vol = 0, cur_i2s = 0;
                (void)tfa_read_reg(d->tfa_qup, 0x06U, &cur_vol);
                (void)tfa_read_reg(d->tfa_qup, 0x04U, &cur_i2s);
                reg_log_dword(L"TfaActiveStatus", st);
                reg_log_dword(L"TfaActiveVol", cur_vol);
                reg_log_dword(L"TfaActiveI2s", cur_i2s);
            }
        }
        if ((ULONG)st != d->tfa_peak_status) {
            d->tfa_peak_status = st;
            reg_log_dword(L"TfaPeakStatus", st);
        }
    }
    if ((ULONG)st != d->tfa_last_status) {
        d->tfa_last_status = st;
        if (d->tfa_log_changes < 24U || (st & 0x5000U) == 0x5000U) {
            d->tfa_log_changes++;
            reg_log_dword(L"TfaStatus", st);
            reg_log_dword(L"TfaSysNow", sys);
            reg_log_dword(L"TfaClksSeen", d->tfa_clks_seen);
            reg_log_dword(L"TfaAmpsSeen", d->tfa_amps_seen);
        }
    } else if ((st & 0x5002U) != 0U && (d->tfa_clks_seen == 1U || (d->tfa_clks_seen & 15U) == 0U)) {
        reg_log_dword(L"TfaClksSeen", d->tfa_clks_seen);
        reg_log_dword(L"TfaAmpsSeen", d->tfa_amps_seen);
    }
}

static int rmi_write_reg(volatile ULONG *qup, UCHAR reg, UCHAR val) {
    UCHAR b[2] = { reg, val };
    return qup_i2c_write(qup, b, 2U);
}

static int rmi_read_reg(volatile ULONG *qup, UCHAR reg, UCHAR *buf, ULONG len) {
    if (qup_i2c_write(qup, &reg, 1U) != 0) return -1;
    return qup_i2c_read(qup, buf, len);
}

static int rmi_write_block(volatile ULONG *qup, UCHAR reg, const UCHAR *data, ULONG len) {
    UCHAR b[18];
    if (len == 0U || len > 16U) return -1;
    b[0] = reg;
    for (ULONG i = 0; i < len; ++i) b[i + 1U] = data[i];
    return qup_i2c_write(qup, b, len + 1U);
}

static BOOLEAN s3718_write_and_verify_ctrl8(volatile ULONG *qup, UCHAR reg8, UCHAR *c8, ULONG c8_len,
                                            USHORT want_x, USHORT want_y, USHORT *rb_x, USHORT *rb_y) {
    c8[0] = (UCHAR)(want_x & 0xFFU);
    c8[1] = (UCHAR)(want_x >> 8);
    c8[2] = (UCHAR)(want_y & 0xFFU);
    c8[3] = (UCHAR)(want_y >> 8);
    UCHAR rb[4] = { 0, 0, 0, 0 };
    if (rmi_write_block(qup, reg8, c8, c8_len) == 0 &&
        rmi_read_reg(qup, reg8, rb, 4U) == 0) {
        *rb_x = (USHORT)rb[0] | ((USHORT)rb[1] << 8);
        *rb_y = (USHORT)rb[2] | ((USHORT)rb[3] << 8);
        if (*rb_x == want_x && *rb_y == want_y) {
            return 1U;
        }
    }
    /* Fallback: subpacket-0 (4-byte) write in case firmware latches max_x/max_y independently */
    if (c8_len > 4U &&
        rmi_write_block(qup, reg8, c8, 4U) == 0 &&
        rmi_read_reg(qup, reg8, rb, 4U) == 0) {
        *rb_x = (USHORT)rb[0] | ((USHORT)rb[1] << 8);
        *rb_y = (USHORT)rb[2] | ((USHORT)rb[3] << 8);
        if (*rb_x == want_x && *rb_y == want_y) {
            return 1U;
        }
    }
    return 0U;
}

static void s3718_program_ctrl8(OP3_DEV_EXT *d) {
    if (!d->f12_has_ctrl8 || d->f12_ctrl == 0U) {
        d->sensor_max_x = OP3_PANEL_WIDTH - 1U;
        d->sensor_max_y = OP3_PANEL_HEIGHT - 1U;
        return;
    }
    UCHAR reg8 = (UCHAR)(d->f12_ctrl + d->f12_ctrl8_off);
    ULONG c8_len = (d->f12_ctrl8_size >= 4U && d->f12_ctrl8_size <= 16U) ? (ULONG)d->f12_ctrl8_size : 14U;
    UCHAR c8[16];
    mem_zero(c8, sizeof(c8));
    if (rmi_read_reg(d->qup, reg8, c8, c8_len) != 0) {
        d->sensor_max_x = OP3_PANEL_WIDTH - 1U;
        d->sensor_max_y = OP3_PANEL_HEIGHT - 1U;
        return;
    }

    USHORT orig_x = (USHORT)c8[0] | ((USHORT)c8[1] << 8);
    USHORT orig_y = (USHORT)c8[2] | ((USHORT)c8[3] << 8);
    if (d->ctrl8_orig == 0U) {
        d->ctrl8_orig = ((ULONG)orig_y << 16) | (ULONG)orig_x;
    }

    USHORT rb_x = orig_x, rb_y = orig_y;
    BOOLEAN ok = s3718_write_and_verify_ctrl8(
        d->qup, reg8, c8, c8_len, OP3_HID_MAX_X, OP3_HID_MAX_Y, &rb_x, &rb_y);
    if (!ok) {
        /* 12-bit-safe 2x sub-pixel fallback (2159x3839 <= 4095) if firmware clamps 13-bit max_y */
        ok = s3718_write_and_verify_ctrl8(
            d->qup, reg8, c8, c8_len, OP3_SUBPIXEL2X_MAX_X, OP3_SUBPIXEL2X_MAX_Y, &rb_x, &rb_y);
    }
    if (!ok) {
        /* Never leave CTRL08 in an asymmetric clamped state; restore original max_x/max_y and re-read */
        if (orig_x >= 100U && orig_y >= 100U) {
            (void)s3718_write_and_verify_ctrl8(d->qup, reg8, c8, c8_len, orig_x, orig_y, &rb_x, &rb_y);
        }
        UCHAR rb[4] = { 0, 0, 0, 0 };
        if (rmi_read_reg(d->qup, reg8, rb, 4U) == 0) {
            rb_x = (USHORT)rb[0] | ((USHORT)rb[1] << 8);
            rb_y = (USHORT)rb[2] | ((USHORT)rb[3] << 8);
        }
    }

    d->ctrl8_readback = ((ULONG)rb_y << 16) | (ULONG)rb_x;
    d->sensor_max_x = (rb_x >= 100U) ? rb_x : (OP3_PANEL_WIDTH - 1U);
    d->sensor_max_y = (rb_y >= 100U) ? rb_y : (OP3_PANEL_HEIGHT - 1U);
}

static __attribute__((minsize)) ULONG s3718_configure_active(OP3_DEV_EXT *d) {
    /* Configure F01: Configured=1 | NoSleep=1 (0x84, matching OP3 synaptics_sleep_mode_enable(0))
     * so S3718 never drops from 120 Hz active scan into ~25 Hz doze during slow scrolling,
     * and enable F12 2D touch attention interrupt (bit 2). */
    rmi_write_reg(d->qup, d->f01_ctrl, RMI_F01_CTRL0_ACTIVE);
    rmi_write_reg(d->qup, (UCHAR)(d->f01_ctrl + 1U), 0x04U);

    /* Program sub-pixel resolution into F12_2D_CTRL08 and lock sensor_max_{x,y} to verified readback. */
    s3718_program_ctrl8(d);

    ULONG ctrl20_snap = 0U;
    if (d->f12_has_ctrl20) {
        UCHAR c20[3] = { 0, 0, 0 };
        UCHAR reg20 = (UCHAR)(d->f12_ctrl + d->f12_ctrl20_off);
        if (rmi_read_reg(d->qup, reg20, c20, sizeof(c20)) == 0) {
            ctrl20_snap = (ULONG)c20[0] | ((ULONG)c20[1] << 8) | ((ULONG)c20[2] << 16);
            /* Force F12 Continuous Reporting Mode (bits 2:0 = 0) so Reduced Reporting deadband (1)
             * cannot quantize slow drags into multi-pixel steps, while preserving AbsPosFilt (bit 3+). */
            if ((c20[2] & RMI_F12_REPORT_MODE_MASK) != 0U) {
                c20[2] &= (UCHAR)~RMI_F12_REPORT_MODE_MASK;
                (void)rmi_write_block(d->qup, reg20, c20, sizeof(c20));
            }
        }
    }
    return ctrl20_snap;
}

static int s3718_init(OP3_DEV_EXT *d) {
    if (qup_init_rate(d->qup, QUP_I2C_CLK_400KHZ) != 0) return -1;
    if (rmi_write_reg(d->qup, 0xFFU, 0x00U) != 0) return -2;

    d->f01_query = 0x33U;
    d->f01_ctrl  = 0x0EU;
    d->f01_data  = 0x06U;
    d->f12_query = 0U;
    d->f12_ctrl  = 0U;
    d->f12_data  = 0x08U;
    d->f12_data1_off  = 0U;
    d->f12_data15_off = 0U;
    d->f12_has_data15 = 0U;
    d->f12_ctrl8_off  = 0U;
    d->f12_has_ctrl8  = 0U;
    d->f12_ctrl8_size = 14U;
    d->f12_ctrl20_off = 0U;
    d->f12_has_ctrl20 = 0U;
    d->sensor_max_x   = OP3_PANEL_WIDTH - 1U;
    d->sensor_max_y   = OP3_PANEL_HEIGHT - 1U;
    d->ctrl8_orig     = 0U;
    d->ctrl8_readback = 0U;

    for (ULONG e = 0xE9U; e >= 0x0AU; e -= 6U) {
        UCHAR ent[6];
        if (rmi_read_reg(d->qup, (UCHAR)e, ent, 6U) != 0) return -3;
        if (ent[5] == 0x00U || ent[5] == 0xFFU) break;
        if (ent[5] == 0x01U) {
            d->f01_query = ent[0];
            d->f01_ctrl  = ent[2];
            d->f01_data  = ent[3];
        } else if (ent[5] == 0x12U) {
            d->f12_query = ent[0];
            d->f12_ctrl  = ent[2];
            d->f12_data  = ent[3];
        }
    }

    /* Discover F12_CTRL08 (sensor max X/Y), F12_CTRL20 (reporting mode), and F12_DATA15
     * (16-bit Object Attention bitmask) via RMI4 F12_QUERY5/QUERY6/QUERY8 from Synaptics DSX 2.6. */
    if (d->f12_query != 0U) {
        UCHAR q5[4] = { 0, 0, 0, 0 };
        if (d->f12_ctrl != 0U &&
            rmi_read_reg(d->qup, (UCHAR)(d->f12_query + 5U), q5, sizeof(q5)) == 0) {
            /* q5[0] = size_of_query6; q5[1..3] = ctrl0..ctrl23 presence bits. */
            if ((q5[2] & 0x01U) != 0U) {
                UCHAR off8 = 0U;
                for (ULONG b = 0U; b < 8U; ++b) {
                    if (q5[1] & (1U << b)) off8++;
                }
                d->f12_ctrl8_off = off8;
                d->f12_has_ctrl8 = 1U;
                d->f12_ctrl8_size = 14U;
                if (q5[0] > 0U) {
                    UCHAR q6[32];
                    ULONG q6_len = (q5[0] < sizeof(q6)) ? (ULONG)q5[0] : (ULONG)sizeof(q6);
                    if (rmi_read_reg(d->qup, (UCHAR)(d->f12_query + 6U), q6, q6_len) == 0) {
                        ULONG idx = 0U;
                        for (ULONG r = 0U; r < 8U && idx < q6_len; ++r) {
                            if ((q5[1] & (1U << r)) == 0U) continue;
                            idx += (q6[idx] == 0U) ? 3U : 1U;
                            while (idx < q6_len && (q6[idx] & 0x80U) != 0U) idx++;
                            idx++;
                        }
                        if (idx < q6_len && q6[idx] >= 4U && q6[idx] <= 16U) {
                            d->f12_ctrl8_size = q6[idx];
                        }
                    }
                }
            }
            if ((q5[3] & 0x10U) != 0U) {
                ULONG cmask = ((ULONG)q5[1] | ((ULONG)q5[2] << 8) | ((ULONG)q5[3] << 16)) & 0x0FFFFFU;
                UCHAR coff = 0U;
                for (ULONG b = 0U; b < 20U; ++b) {
                    if (cmask & (1UL << b)) coff++;
                }
                d->f12_ctrl20_off = coff;
                d->f12_has_ctrl20 = 1U;
            }
        }

        UCHAR q8_size = 0U;
        if (rmi_read_reg(d->qup, (UCHAR)(d->f12_query + 7U), &q8_size, 1U) == 0 &&
            q8_size >= 2U) {
            UCHAR q8[4] = { 0, 0, 0, 0 };
            ULONG rlen = (q8_size < sizeof(q8)) ? (ULONG)q8_size : (ULONG)sizeof(q8);
            if (rmi_read_reg(d->qup, (UCHAR)(d->f12_query + 8U), q8, rlen) == 0) {
                /* q8[0] = size_of_query9; q8[1] = data0..data7; q8[2] = data8..data15. */
                d->f12_data1_off = (UCHAR)(q8[1] & 0x01U);
                if (q8_size >= 3U && (q8[2] & 0x80U) != 0U) {
                    ULONG dmask = ((ULONG)q8[1] | ((ULONG)q8[2] << 8)) & 0x7FFFU;
                    UCHAR doff = 0U;
                    for (ULONG b = 0U; b < 15U; ++b) {
                        if (dmask & (1UL << b)) doff++;
                    }
                    d->f12_data15_off = doff;
                    d->f12_has_data15 = 1U;
                }
            }
        }
    }

    UCHAR pid[10];
    mem_zero(pid, sizeof(pid));
    if (rmi_read_reg(d->qup, (UCHAR)(d->f01_query + 11U), pid, 10U) == 0) {
        ULONG p0 = ((ULONG)pid[0] << 24) | ((ULONG)pid[1] << 16) | ((ULONG)pid[2] << 8) | pid[3];
        reg_log_dword(L"ProdId0", p0);
    }

    ULONG ctrl20_snap = s3718_configure_active(d);
    d->ts_gpio87_cfg  = op3_tlmm_read_pin(87U);
    d->ts_gpio88_cfg  = op3_tlmm_read_pin(88U);
    d->ts_gpio125_cfg = d->tlmm125 ? d->tlmm125[0] : 0U;
    reg_log_dword(L"F12Data15Reg", d->f12_has_data15 ? (ULONG)(d->f12_data + d->f12_data15_off) : 0U);
    if (d->f12_has_ctrl8) {
        reg_log_dword(L"F12Ctrl08Reg", ((ULONG)d->f12_ctrl8_size << 8) | (ULONG)(d->f12_ctrl + d->f12_ctrl8_off));
        reg_log_dword(L"F12Ctrl08Orig", d->ctrl8_orig);
        reg_log_dword(L"F12Ctrl08Readback", d->ctrl8_readback);
    }
    if (d->f12_has_ctrl20) {
        reg_log_dword(L"F12Ctrl20Init", ctrl20_snap);
    }
    /* Clear any pending startup IRQ */
    UCHAR st[2];
    rmi_read_reg(d->qup, d->f01_data, st, 2U);
    return 0;
}

static int s1302_configure(OP3_DEV_EXT *d, UCHAR status[2]) {
    volatile ULONG *qup = d->key_qup;
    if (rmi_write_reg(qup, d->key_f01_ctrl, 0x80U) != 0 ||
        rmi_write_reg(qup, (UCHAR)(d->key_f01_ctrl + 1U), 0x7FU) != 0) {
        return -1;
    }
    return rmi_read_reg(qup, d->key_f01_data, status, 2U);
}

static int s1302_init(OP3_DEV_EXT *d) {
    volatile ULONG *qup = d->key_qup;
    if (qup_init(qup) != 0 || rmi_write_reg(qup, 0xFFU, 0U) != 0) return -1;

    UCHAR f01[6];
    if (rmi_read_reg(qup, 0xE3U, f01, sizeof(f01)) != 0 || f01[5] != 0x01U) return -2;
    d->key_f01_ctrl = f01[2];
    d->key_f01_data = f01[3];
    UCHAR status[2];
    if (s1302_configure(d, status) != 0) return -3;
    d->key_enable = 7U;
    return 0;
}

static int s1302_read_keys(OP3_DEV_EXT *d, UCHAR *keys) {
    volatile ULONG *qup = d->key_qup;
    UCHAR status[2];
    if (rmi_write_reg(qup, 0xFFU, 0U) != 0 ||
        rmi_read_reg(qup, d->key_f01_data, status, sizeof(status)) != 0) return -1;
    if ((status[0] & 0x80U) != 0U && s1302_configure(d, status) != 0) return -1;
    if (rmi_write_reg(qup, 0xFFU, 2U) != 0) return -1;
    int result = rmi_read_reg(qup, 0U, keys, 1U);
    if (rmi_write_reg(qup, 0xFFU, 0U) != 0) return -1;
    return result;
}

/* ---- Cancel routine and report delivery ---- */
/* Every queued HID read acquires one rundown unit BEFORE publishing its pointer.
 * Remove waits for both producer completions and IoCancelIrp callbacks. */
static __attribute__((noinline,minsize)) void op3_read_done(OP3_DEV_EXT *d) {
    KIRQL irql=KeAcquireSpinLockRaiseToDpc(&d->lock);
    if(--d->pending_outstanding==0U)KeSetEvent(&d->pending_drained,0,0);
    KeReleaseSpinLock(&d->lock,irql);
}
static __attribute__((minsize)) void op3_cancel_read(DEVICE_OBJECT *fdo, IRP *irp) {
    HID_DEVICE_EXTENSION *hext = (HID_DEVICE_EXTENSION *)fdo->DeviceExtension;
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)hext->MiniDeviceExtension;
    KIRQL old_irql;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    for (ULONG i = 0; i < PENDING_IRP_SLOTS; ++i) {
        if (d->pending_irps[i] == irp) {
            d->pending_irps[i] = 0;
        }
    }
    KeReleaseSpinLock(&d->lock, old_irql);
    irp->IoStatus.Status = STATUS_CANCELLED;
    irp->IoStatus.Information = 0;
    IofCompleteRequest(irp, 0);
    op3_read_done(d);
}

static __attribute__((minsize)) IRP *op3_pop_pending_irp_locked(OP3_DEV_EXT *d) {
    while (d->pending_tail != d->pending_head) {
        IRP *irp = d->pending_irps[d->pending_tail];
        d->pending_irps[d->pending_tail] = 0;
        d->pending_tail = (d->pending_tail + 1U) & (PENDING_IRP_SLOTS - 1U);
        if (!irp) continue;
        KIRQL cancel_irql;
        IoAcquireCancelSpinLock(&cancel_irql);
        if (!irp->Cancel) {
            irp->CancelRoutine = 0;
            IoReleaseCancelSpinLock(cancel_irql);
            return irp;
        }
        IoReleaseCancelSpinLock(cancel_irql);
    }
    return 0;
}

static __attribute__((minsize)) BOOLEAN op3_push_reports(OP3_DEV_EXT *d, const UCHAR reports[][REPORT_BYTES], ULONG count) {
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    ULONG space = (d->ring_tail - d->ring_head - 1U) & (QUEUE_SLOTS - 1U);
    if (count > space) {
        /* Reject the entire hybrid multi-touch frame intact so contacts are never truncated. */
        KeReleaseSpinLock(&d->lock, old_irql);
        return 0;
    }
    for (ULONG i = 0; i < count; ++i) {
        mem_copy(d->ring[d->ring_head], reports[i], REPORT_BYTES);
        d->ring_head = (d->ring_head + 1U) & (QUEUE_SLOTS - 1U);
    }
    KeReleaseSpinLock(&d->lock, old_irql);

    /* Drain queued reports to waiting IRPs one at a time so synchronous re-entrant
     * IOCTL_HID_READ_REPORT resubmissions inside IofCompleteRequest stay strictly FIFO. */
    for (;;) {
        UCHAR rep[REPORT_BYTES];
        old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
        if (d->ring_tail == d->ring_head) {
            KeReleaseSpinLock(&d->lock, old_irql);
            break;
        }
        IRP *irp = op3_pop_pending_irp_locked(d);
        if (!irp) {
            KeReleaseSpinLock(&d->lock, old_irql);
            break;
        }
        mem_copy(rep, d->ring[d->ring_tail], REPORT_BYTES);
        d->ring_tail = (d->ring_tail + 1U) & (QUEUE_SLOTS - 1U);
        KeReleaseSpinLock(&d->lock, old_irql);

        IO_STACK_LOCATION *sl = irp->CurrentStackLocation;
        ULONG out_len = sl->Parameters.DeviceIoControl.OutputBufferLength;
        ULONG copy_len = (out_len < REPORT_BYTES) ? out_len : REPORT_BYTES;
        if (irp->UserBuffer && copy_len > 0) {
            mem_copy(irp->UserBuffer, rep, copy_len);
        }
        irp->IoStatus.Status = STATUS_SUCCESS;
        irp->IoStatus.Information = copy_len;
        IofCompleteRequest(irp, IO_MOUSE_INCREMENT);
        op3_read_done(d);
    }
    return 1;
}

static BOOLEAN op3_is_oobe_zoom(void) {
    /* VIG0's padded stride identifies the GOP with the zoomed footer. */
    const volatile ULONG *pipe = (const volatile ULONG *)
        MmMapIoSpaceEx(0x00905000ULL, 0x1000U, 0x202U /* PAGE_READONLY | PAGE_NOCACHE */);
    if (!pipe) {
        return 0;
    }
    BOOLEAN zoom = pipe[0x00U / 4U] == ((OP3_ZOOM_HEIGHT << 16U) | OP3_ZOOM_WIDTH)
        && pipe[0x14U / 4U] == OP3_ZOOM_SCANOUT_BASE
        && (pipe[0x24U / 4U] & 0xFFFFU) == OP3_ZOOM_STRIDE;
    MmUnmapIoSpace((PVOID)pipe, 0x1000U);
    return zoom;
}

static USHORT op3_scale_touch_coord(USHORT raw, USHORT sensor_max, USHORT hid_max) {
    if (sensor_max == 0U) sensor_max = hid_max;
    if (raw >= sensor_max) return hid_max;
    if (sensor_max == hid_max) return raw;
    ULONG scaled = ((ULONG)raw * (ULONG)hid_max + ((ULONG)sensor_max >> 1)) / (ULONG)sensor_max;
    return (scaled > (ULONG)hid_max) ? hid_max : (USHORT)scaled;
}

static void op3_map_zoomed_touch(USHORT *x, USHORT *y) {
    const ULONG output_top = (OP3_ZOOM_FOOTER_OUT * 3U * OP3_SUBPIXEL_SCALE) / 2U;
    const ULONG source_top = (OP3_ZOOM_FOOTER_FIRST * 3U * OP3_SUBPIXEL_SCALE) / 2U;
    const ULONG end = (OP3_ZOOM_FOOTER_END * 3U * OP3_SUBPIXEL_SCALE) / 2U;

    if (*y < output_top) {
        *y = (USHORT)((ULONG)*y * source_top / output_top);
    } else if (*y < end) {
        *y = (USHORT)(source_top + ((ULONG)*y - output_top)
                      * (end - source_top) / (end - output_top));
        /* Map each enlarged half back into the corresponding original button (4x sub-pixel space). */
        *x = (USHORT)((ULONG)*x / 2U + (*x < (OP3_HID_WIDTH / 2U)
            ? (OP3_HID_WIDTH / 8U) : ((OP3_HID_WIDTH * 3U) / 8U)));
    }
}

static void op3_log_touch(OP3_DEV_EXT *d) {
    ULONG snapshot[] = {
        d->touch_frames, d->touch_moves, d->touch_lifts, d->touch_edges,
        d->touch_peak, d->touch_deferrals,
        d->touch_min_x | ((ULONG)d->touch_min_y << 16),
        d->touch_max_x | ((ULONG)d->touch_max_y << 16)
    };
    reg_log_value(L"TouchStats", 3 /* REG_BINARY */, snapshot, sizeof(snapshot));
}

static void op3_note_touch_frame(OP3_DEV_EXT *d, const FINGER_STATE cur[MAX_FINGERS]) {
    ULONG active = 0, lifts = 0;
    BOOLEAN moved = 0;
    for (ULONG i = 0; i < MAX_FINGERS; ++i) {
        if (cur[i].down) {
            active++;
            USHORT x = cur[i].x, y = cur[i].y;
            if (x < d->touch_min_x) d->touch_min_x = x;
            if (y < d->touch_min_y) d->touch_min_y = y;
            if (x > d->touch_max_x) d->touch_max_x = x;
            if (y > d->touch_max_y) d->touch_max_y = y;
            if (x <= 108U * OP3_SUBPIXEL_SCALE) d->touch_edges |= 1U;
            if (x >= OP3_HID_MAX_X - 108U * OP3_SUBPIXEL_SCALE) d->touch_edges |= 2U;
            if (y <= 192U * OP3_SUBPIXEL_SCALE) d->touch_edges |= 4U;
            if (y >= OP3_HID_MAX_Y - 192U * OP3_SUBPIXEL_SCALE) d->touch_edges |= 8U;
            if (d->prev[i].down && (x != d->prev[i].x || y != d->prev[i].y)) moved = 1;
        } else if (d->prev[i].down) {
            lifts++;
        }
    }
    d->touch_frames++;
    d->touch_moves += moved;
    d->touch_lifts += lifts;
    if (active > d->touch_peak) d->touch_peak = active;
    /* Never call ZwFlushKey inside the touch polling loop (causes scroll stutter);
     * op3_fpc_thread flushes TouchStats periodically every ~4 s in the background. */
}

static USHORT op3_query_scan_time_100us(void) {
    /* KeQueryInterruptTime() reads KI_USER_SHARED_DATA (quantized to >= 1 ms timer ticks);
     * KeQueryInterruptTimePrecise(&qpc) interpolates directly from the 19.2 MHz ARM CNTPCT QPC. */
    ULONGLONG qpc_ts = 0ULL;
    return (USHORT)((KeQueryInterruptTimePrecise(&qpc_ts) / 1000ULL) & 0xFFFFU);
}

static void op3_process_touch(OP3_DEV_EXT *d, BOOLEAN touch_pending) {
    /* Capture frame timestamp immediately on ATTN detection before I2C transfers,
     * or reuse the original timestamp if retrying a backpressured frame without new ATTN. */
    USHORT frame_scan_time = (touch_pending || !d->touch_retry)
        ? op3_query_scan_time_100us()
        : d->retry_scan_time;

    op3_ensure_blsp_clocks(d, 0);
    UCHAR st[2] = { 0, 0 };
    if (rmi_read_reg(d->qup, d->f01_data, st, 2U) != 0) {
        qup_init_rate(d->qup, QUP_I2C_CLK_400KHZ);
        d->retry_scan_time = frame_scan_time;
        d->touch_retry = 1;
        return;
    }
    if (st[0] & 0x80U) {
        /* Controller reset — restore NoSleep=1 active mode, F12 continuous mode & F12 IRQ */
        (void)s3718_configure_active(d);
    }
    if ((st[1] & 0x04U) == 0U && !d->touch_retry) {
        return;
    }

    /* Determine active slot span via F12_DATA15 Object Attention (matching OP3 synaptics_driver_s3320.c
     * & DSX F12_DATA_15_WORKAROUND) so 1-finger scrolls read 8 B (~0.27 ms) instead of 80 B (~2.0 ms),
     * while multi-touch up to 10 fingers reads all active + previously-down slots cleanly. */
    ULONG prev_slots = 0U;
    for (ULONG i = 0; i < MAX_FINGERS; ++i) {
        if (d->prev[i].down) prev_slots = i + 1U;
    }
    ULONG slots_to_read = MAX_FINGERS;
    if (d->f12_has_data15) {
        UCHAR oa[2] = { 0, 0 };
        if (rmi_read_reg(d->qup, (UCHAR)(d->f12_data + d->f12_data15_off), oa, 2U) == 0) {
            ULONG attn = (((ULONG)oa[1] << 8) | oa[0]) & ((1UL << MAX_FINGERS) - 1UL);
            ULONG attn_slots = 0U;
            while (attn != 0U) {
                attn_slots++;
                attn >>= 1U;
            }
            slots_to_read = (attn_slots > prev_slots) ? attn_slots : prev_slots;
        }
    }

    UCHAR raw[MAX_FINGERS * 8U];
    if (slots_to_read > 0U) {
        if (rmi_read_reg(d->qup, (UCHAR)(d->f12_data + d->f12_data1_off), raw, slots_to_read * 8U) != 0) {
            d->retry_scan_time = frame_scan_time;
            d->touch_retry = 1;
            return;
        }
    }

    /* Count fingers to report (active contacts + freshly lifted contacts) */
    UCHAR total_contacts = 0;
    FINGER_STATE cur[MAX_FINGERS];
    for (ULONG i = 0; i < MAX_FINGERS; ++i) {
        if (i < slots_to_read) {
            const UCHAR *p = &raw[i * 8U];
            /* Synaptics RMI4 F12_DATA1 encodes full 16-bit little-endian coordinates (DSX 2.6 L519-522, L1337-1338). */
            USHORT raw_x = (USHORT)p[1] | ((USHORT)p[2] << 8);
            USHORT raw_y = (USHORT)p[3] | ((USHORT)p[4] << 8);
            USHORT x = op3_scale_touch_coord(raw_x, d->sensor_max_x, OP3_HID_MAX_X);
            USHORT y = op3_scale_touch_coord(raw_y, d->sensor_max_y, OP3_HID_MAX_Y);
            if (d->zoom_footer) {
                op3_map_zoomed_touch(&x, &y);
            }
            cur[i].down = (p[0] & 0x03U) != 0U;
            cur[i].x = cur[i].down ? x : d->prev[i].x;
            cur[i].y = cur[i].down ? y : d->prev[i].y;
        } else {
            cur[i].down = 0U;
            cur[i].x = d->prev[i].x;
            cur[i].y = d->prev[i].y;
        }
        if (cur[i].down || d->prev[i].down) {
            total_contacts++;
        }
    }

    if (!total_contacts) {
        d->touch_retry = 0;
        return;
    }

    /* win32kbase!RimComputeFrameScanTime rejects non-advancing Scan Time (cmp cur, prev; bls)
     * and disables hardware Scan Time for the rest of the stroke. Enforce strict +1 monotonicity. */
    USHORT scan_time = frame_scan_time;
    if (d->scan_time_valid && scan_time == d->last_scan_time) {
        scan_time = (USHORT)((scan_time + 1U) & 0xFFFFU);
    }

    /* Hybrid multi-touch: first report in frame carries Contact Count = N, subsequent = 0.
     * Every packet in the same frame carries the identical QPC-derived 100 us Scan Time. */
    UCHAR reports[MAX_FINGERS][REPORT_BYTES];
    ULONG count = 0;
    for (ULONG i = 0; i < MAX_FINGERS; ++i) {
        if (cur[i].down || d->prev[i].down) {
            UCHAR *rep = reports[count];
            rep[0] = 1U;
            rep[1] = cur[i].down ? 0x03U : 0x00U;
            rep[2] = (UCHAR)i;
            rep[3] = (UCHAR)(cur[i].x & 0xFFU);
            rep[4] = (UCHAR)(cur[i].x >> 8);
            rep[5] = (UCHAR)(cur[i].y & 0xFFU);
            rep[6] = (UCHAR)(cur[i].y >> 8);
            rep[7] = (UCHAR)(scan_time & 0xFFU);
            rep[8] = (UCHAR)(scan_time >> 8);
            rep[9] = count == 0U ? total_contacts : 0U;
            count++;
        }
    }
    if (!op3_push_reports(d, reports, count)) {
        d->retry_scan_time = frame_scan_time;
        d->touch_retry = 1;
        d->touch_deferrals++;
        return;
    }
    d->last_scan_time = scan_time;
    d->scan_time_valid = 1U;
    d->touch_retry = 0;
    op3_note_touch_frame(d, cur);
    mem_copy(d->prev, cur, sizeof(cur));
}

static __attribute__((noinline)) void op3_emit_key_mask(OP3_DEV_EXT *d) {
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    UCHAR keys = (UCHAR)((d->s1302_keys | (d->fpc_down ? 0x04U : 0U)) & (UCHAR)d->key_enable);
    BOOLEAN same = (keys == d->key_last), pressed = (keys & ~d->key_last) != 0U;
    KeReleaseSpinLock(&d->lock, old_irql);
    if (same) return;

    const UCHAR report[1][REPORT_BYTES] = { { 3U, keys } };
    if (op3_push_reports(d, report, 1U)) {
        if (pressed) d->key_pulse = 1U;
        old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
        d->key_last = keys;
        d->key_seen |= keys;
        d->key_reports++;
        ULONG seen = d->key_seen, last = d->key_last, reps = d->key_reports;
        KeReleaseSpinLock(&d->lock, old_irql);
        reg_log_dword(L"KeySeen", seen);
        reg_log_dword(L"KeyLast", last);
        reg_log_dword(L"KeyReports", reps);
    } else {
        d->key_retry = 1;
    }
}

static void op3_process_keys(OP3_DEV_EXT *d) {
    op3_ensure_blsp_clocks(d, 0);
    UCHAR keys = 0;
    d->key_retry = 0;
    if (s1302_read_keys(d, &keys) != 0) {
        if (d->key_errors < 3U) {
            d->key_errors++;
            (void)qup_init(d->key_qup);
        }
        if (d->key_errors < 3U) {
            d->key_retry = 1;
            return;
        }
        keys = 0; /* Release any held key if the controller stops responding. */
    } else {
        d->key_errors = 0;
    }
    /* Physical OP3 layout: S1302 bit 0 = Left dot (Back -> HID bit 1),
     * S1302 bit 1 = Right dot (Search -> HID bit 0). */
    d->s1302_keys = (UCHAR)(((keys & 0x01U) << 1) | ((keys & 0x02U) >> 1));
}

static void op3_process_navigation(OP3_DEV_EXT *d) {
    if (d->fpc_home_release_at && d->fpc_down &&
        KeQueryInterruptTime() >= d->fpc_home_release_at) {
        d->fpc_down = 0;
    } else if (!d->fpc_down && !d->fpc_home_release_at && d->fpc_home_pending) {
        BOOLEAN take = 0U;
        KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
        if (!d->fpc_bio_active && d->fpc_home_pending != 0U) {
            d->fpc_home_pending--;
            take = 1U;
        }
        KeReleaseSpinLock(&d->lock, old_irql);
        if (take) {
            d->fpc_down = 1U;
        }
    }
    op3_btn_led_notify_nav(&d->btn_led,
        (UCHAR)((d->s1302_keys | (d->fpc_down ? 0x04U : 0U)) & (UCHAR)d->key_enable),
        KeQueryInterruptTime());
    op3_emit_key_mask(d);
    if (d->fpc_down && !d->fpc_home_release_at &&
        ((d->key_last & 0x04U) || !(d->key_enable & 0x04U))) {
        /* Time the pulse from the queued down report, even under HID backpressure. */
        d->fpc_home_release_at = KeQueryInterruptTime() + 600000ULL;
    } else if (!d->fpc_down && d->fpc_home_release_at && !(d->key_last & 0x04U)) {
        d->fpc_home_release_at = 0;
        reg_log_dword(L"FpcHomeCount", ++d->fpc_home_count);
    }
}

/* Alert slider -> ringer profile. Same three effects as ShellChrome!Shell_SetRingerVibrateState on
 * 14393.953 (0x10143b70, 0x1007d6ec): RingerOn of the endpoint, RingerVibrateState, then the WNF
 * notification. Media volume and mute are not touched. Applied once per slider move and once at boot:
 * a profile chosen by hand in Windows stays until the slider is moved again. */
#define OP3_SLIDER_CONFIRM_100NS  300000LL      /* 30 ms second look, instead of the next poll */
#define OP3_SLIDER_MAX_TRIES      240U          /* SOFTWARE hive and WNF are not there yet early in boot */
/* Existing keys only, relative to root when there is one. */
static __attribute__((noinline,minsize)) NTSTATUS op3_open_existing(HANDLE *h, HANDLE root, const WCHAR *path) {
    UNICODE_STRING u;
    RtlInitUnicodeString(&u, path);
    OBJECT_ATTRIBUTES oa = { sizeof(oa), root, &u, 0x00000240U /* OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE */, 0, 0 };
    return ZwOpenKey(h, 0x00000002U /* KEY_SET_VALUE */, &oa);
}
static __attribute__((noinline,minsize)) NTSTATUS op3_set_existing(HANDLE root, const WCHAR *path, const WCHAR *name, ULONG val) {
    UNICODE_STRING u;
    HANDLE h = 0;
    NTSTATUS st = op3_open_existing(&h, root, path);
    if (!NT_SUCCESS(st)) return st;
    RtlInitUnicodeString(&u, name);
    st = ZwSetValueKey(h, &u, 0, 4 /* REG_DWORD */, &val, sizeof(val));
    ZwClose(h);
    return st;
}
static __attribute__((noinline,minsize)) NTSTATUS op3_slider_apply(ULONG pos) {
    /* One object, one relocation: the file has to stay within its 40960 byte slot. */
    static const struct {
        ULONG wnf[2];
        WCHAR ms[37], sounds[19], state[19], settings[21], ringer_on[9], endpoint[3][13];
    } k = {
        { 0xA3BC6C75U, 0x418A063EU },
        L"\\Registry\\Machine\\Software\\Microsoft", L"EventSounds\\Sounds", L"RingerVibrateState",
        L"Shell\\SoundsSettings", L"RingerOn", { L"SpeakerPhone", L"Handset", L"WiredHeadset" }
    };
    ULONG ring = pos == OP3_SLIDER_POS_NORMAL;
    ULONG state = (ring << 1) | (pos != OP3_SLIDER_POS_MUTE);        /* 0 silent, 1 vibrate, 3 ring + vibrate */
    HANDLE ms = 0, snd = 0;
    NTSTATUS st = op3_open_existing(&ms, 0, k.ms);
    if (!NT_SUCCESS(st)) return st;
    st = op3_set_existing(ms, k.sounds, k.state, state);
    if (NT_SUCCESS(st) && NT_SUCCESS(op3_open_existing(&snd, ms, k.settings))) {
        for (ULONG i = 0; i < 3U; ++i) (void)op3_set_existing(snd, k.endpoint[i], k.ringer_on, ring);
        ZwClose(snd);
    }
    ZwClose(ms);
    return NT_SUCCESS(st) ? ZwUpdateWnfStateData(k.wnf, &state, sizeof(state), 0, 0, 0, 0) : st;
}
static __attribute__((noinline,minsize)) void op3_slider_profile_tick(OP3_DEV_EXT *d) {
    if (d->stop_flag || !__atomic_load_n(&d->fpc_worker.handle, __ATOMIC_ACQUIRE)) return;
    ULONG pos = op3_tristate_slider_tick(&d->slider);
    if (pos == 0U && d->slider.pending_count == 1U) {
        LONGLONG confirm = -OP3_SLIDER_CONFIRM_100NS;
        (void)KeDelayExecutionThread(0, 0, &confirm);
        pos = op3_tristate_slider_tick(&d->slider);
    }
    if (pos == 0U || pos == d->slider_applied) return;               /* mid-slide or bad read: keep the profile */
    if (pos != d->slider_target) { d->slider_target = pos; d->slider_tries = 0U; }
    if (d->slider_tries >= OP3_SLIDER_MAX_TRIES) return;
    NTSTATUS st = op3_slider_apply(pos);
    if (NT_SUCCESS(st)) d->slider_applied = pos;
    /* 1..3 = position applied, 0xC....... = why it was given up */
    if (NT_SUCCESS(st) || ++d->slider_tries == OP3_SLIDER_MAX_TRIES)
        reg_log_dword(L"SliderApplied", NT_SUCCESS(st) ? pos : (ULONG)st);
}

static void op3_poll_s1302_spb(OP3_DEV_EXT *d) {
    if (!d->key_use_spb || !d->s1302_spb.has_conn || d->s1302_spb.gave_up) return;
    if (!d->s1302_spb.inited) {
        d->s1302_spb.tick++;
        if ((d->s1302_spb.tick & 127U) != 1U) return;
        d->s1302_spb.open_tries++;
        if (d->s1302_spb.open_tries > OP3_SPB_MAX_OPEN_TRIES) {
            d->s1302_spb.gave_up = 1U;
            reg_log_dword(L"KeyInitRc", 0xEE51U);
            return;
        }
        if (NT_SUCCESS(op3_spb_s1302_open(&d->s1302_spb))) {
            int irc = op3_spb_s1302_init_chip(&d->s1302_spb, &d->key_f01_ctrl, &d->key_f01_data);
            reg_log_dword(L"KeyInitRc", (ULONG)irc);
            if (irc == 0) {
                d->key_enable = 7U;
                d->key_retry = 1U;
            }
        }
        return;
    }
    if (!d->key_irq) return;
    if (((d->key_irq[1] & 1U) != 0U) && d->s1302_keys == 0U && !d->key_retry) {
        return;
    }
    UCHAR keys = 0U;
    d->key_retry = 0U;
    if (op3_spb_s1302_read_keys(&d->s1302_spb, d->key_f01_ctrl, d->key_f01_data, &keys) != 0) {
        if (d->key_spb_errors < 3U) {
            d->key_spb_errors++;
            d->key_retry = 1U;
            return;
        }
        keys = 0U; /* Release any held key if S1302 stops responding over SPB. */
    } else {
        d->key_spb_errors = 0U;
    }
    UCHAR mapped = (UCHAR)(((keys & 0x01U) << 1) | ((keys & 0x02U) >> 1));
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    d->s1302_keys = mapped;
    KeReleaseSpinLock(&d->lock, old_irql);
}

static __attribute__((noinline, aligned(256))) NTSTATUS op3_fpc_send_once(OP3_DEV_EXT *d, TR_EXECUTE_IN *in, TR_EXECUTE_OUT *out, BOOLEAN internal) {
    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    KeInitializeEvent(&ev, 0 /* NotificationEvent */, 0);
    iosb.Status = STATUS_SUCCESS;
    iosb.Information = 0;
    IRP *irp = IoBuildDeviceIoControlRequest(
        IOCTL_TR_EXECUTE_FUNCTION, d->fpc_dev,
        in, sizeof(*in), out, sizeof(*out),
        internal, &ev, &iosb);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    (irp->CurrentStackLocation - 1)->FileObject = d->fpc_fo;
    NTSTATUS st = IofCallDriver(d->fpc_dev, irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, 0, 0, 0, 0);
        st = iosb.Status;
    }
    return st;
}

static NTSTATUS op3_fpc_send(OP3_DEV_EXT *d, ULONG cmd, ULONG arg, ULONG *ta_status, ULONG *ta_val) {
    if (!d->fpc_dev) return STATUS_DEVICE_NOT_CONNECTED;
    op3_ensure_blsp_clocks(d, 1);
    /* Contiguous 128-byte req+resp in NonPagedPool matching QSEECom_send_cmd (64B req + 64B resp). */
    ULONG *buf = d->fpc_buf;
    mem_zero(buf, sizeof(d->fpc_buf));
    buf[0] = cmd;
    buf[1] = arg;
    buf[17] = 9U; /* resp[1] sentinel = 9 (as lib_fpc_tac_shared.so) */

    TR_EXECUTE_IN in;
    TR_EXECUTE_OUT out;
    mem_zero(&in, sizeof(in));
    mem_zero(&out, sizeof(out));
    in.FunctionCode = 0U; /* SecureAppServiceSend */
    in.InputBufferPtr = (LONGLONG)(intptr_t)&buf[0];
    in.InputBufferLen = 0x40ULL;
    in.OutputBufferPtr = (LONGLONG)(intptr_t)&buf[16];
    in.OutputBufferLen = 0x40ULL;

    NTSTATUS st = op3_fpc_send_once(d, &in, &out, d->fpc_internal);
    if (st == (NTSTATUS)0xC0000010U && !d->fpc_internal) {
        d->fpc_internal = 1U;
        mem_zero(&out, sizeof(out));
        st = op3_fpc_send_once(d, &in, &out, 1U);
    }
    if (ta_status) *ta_status = buf[17];
    if (ta_val) *ta_val = buf[1];
    return st;
}

static BOOLEAN op3_fpc_is_suppressed(OP3_DEV_EXT *d) {
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    ULONG active = d->fpc_bio_active;
    ULONGLONG until = d->fpc_bio_cooldown_until;
    KeReleaseSpinLock(&d->lock, old_irql);
    if (active) return 1U;
    if (until != 0ULL && KeQueryInterruptTime() < until) return 1U;
    return 0U;
}

static void op3_fpc_bio_callback(PVOID ctx, PVOID arg1, PVOID arg2) {
    (void)arg2;
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)ctx;
    if (!d) return;
    ULONG active = (ULONG)(uintptr_t)arg1;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    if (active) {
        d->fpc_bio_active = 1U;
        d->fpc_irq_ready = 0U;
        d->fpc_home_pending = 0U;
        d->fpc_bio_suppress_count++;
    } else {
        d->fpc_bio_cooldown_until = KeQueryInterruptTime() + 15000000ULL; /* 1.5 s cooldown */
        d->fpc_irq_ready = 0U;
        d->fpc_bio_active = 0U;
    }
    KeReleaseSpinLock(&d->lock, old_irql);
}

#include "op3_key_haptics.inc.c"

#define FPC_QUIET 1000000ULL        /* 100 ms: a line that rises so soon after arming is the same finger */

static void op3_poll_fpc(OP3_DEV_EXT *d) {
    if (!d->fpc_irq || d->fpc_state == 3U) return;
    if (op3_fpc_is_suppressed(d)) {
        d->fpc_irq_ready = 0U;
        return;
    }
    d->fpc_tick++;

    if (d->fpc_state == 0U) {
        /* Try opening QcTrEE fpctzapp service once per ~1 s (up to 40 tries). */
        if ((d->fpc_tick & 127U) != 1U) return;
        d->fpc_tries++;
        if (d->fpc_tries > 40U) {
            d->fpc_state = 3U;
            reg_log_dword(L"FpcStage", 0xEE01U);
            return;
        }
        WCHAR *links = 0;
        NTSTATUS st = IoGetDeviceInterfaces(&g_guid_fpctzapp, 0, 0, &links);
        if (!NT_SUCCESS(st) || !links || !links[0]) {
            if (links) ExFreePool(links);
            return;
        }
        UNICODE_STRING u;
        RtlInitUnicodeString(&u, links);
        PVOID fo = 0;
        DEVICE_OBJECT *dev = 0;
        st = IoGetDeviceObjectPointer(&u, FILE_READ_DATA_WRITE_DATA, &fo, &dev);
        ExFreePool(links);
        reg_log_dword(L"FpcOpenRc", (ULONG)st);
        if (!NT_SUCCESS(st) || !dev) return;

        d->fpc_fo = fo;
        d->fpc_dev = dev;
        reg_log_dword(L"FpcStage", 1U);

        ULONG rc = 0xFFU, val = 0;
        st = op3_fpc_send(d, 0x00U /* init_lib */, 0U, &rc, &val);
        reg_log_dword(L"FpcIoctlMode", d->fpc_internal);
        reg_log_dword(L"FpcInitRc", NT_SUCCESS(st) ? rc : (ULONG)st);
        if (!NT_SUCCESS(st) || rc != 0U) {
            d->fpc_state = 3U;
            return;
        }
        (void)op3_fpc_send(d, 0x1DU /* get_mode */, 0U, &rc, &val);
        reg_log_dword(L"FpcWakeCommand", FPC_WAKE_SETUP);
        st = op3_fpc_send(d, FPC_WAKE_SETUP, 0U, &rc, &val);
        reg_log_dword(L"FpcWakeRc", NT_SUCCESS(st) ? rc : (ULONG)st);
        if (!NT_SUCCESS(st) || rc != 0U) {
            d->fpc_state = 3U;
            return;
        }
        d->fpc_state = 1U;
        reg_log_dword(L"FpcStage", 2U);
        reg_log_dword(L"FpcHomeCount", 0U);
        reg_log_dword(L"FpcRearmCount", 0U);
        reg_log_dword(L"FpcQualRc", 0xFFU);
        reg_log_dword(L"FpcRearmRc", 0xFFU);
        return;
    }

    if (d->fpc_state == 1U) {
        /* Standard wake signals finger-down directly on a rising IRQ. */
        ULONGLONG now = KeQueryInterruptTime();
        if ((d->fpc_irq[1] & 1U) == 0U) {
            d->fpc_stuck_since = 0;
            if (now >= d->fpc_quiet_until) {
                d->fpc_irq_ready = 1U;
                d->fpc_retries = 0U;
            }
            return;
        }
        if (!d->fpc_irq_ready) {
            /* The line stays high until the sensor is armed again. If the finger was still there when
             * Windows Hello or the last press armed it, that has to be repeated, or Home would be dead
             * from then on: once after 150 ms, when a normal press is over, then twice a second. */
            if (!d->fpc_stuck_since) d->fpc_stuck_since = now;
            if (d->display_on && now - d->fpc_stuck_since >= (d->fpc_retries ? 5000000ULL : 1500000ULL)) {
                ULONG rc = 0xFFU;
                (void)op3_fpc_send(d, FPC_WAKE_SETUP, 0U, &rc, 0);
                d->fpc_stuck_since = KeQueryInterruptTime();
                d->fpc_quiet_until = d->fpc_stuck_since + FPC_QUIET;
                /* The first one belongs to a normal press; count the others. */
                if (d->fpc_retries++ && d->fpc_recover_count++ < 16U) reg_log_dword(L"FpcRecover", d->fpc_recover_count);
            }
            return;
        }
        /* Let the shell finish startup before servicing Home in this trial. */
        if (KeQueryInterruptTime() < 350000000ULL) return;
        d->fpc_irq_ready = 0;
        op3_btn_led_pulse_fpc(&d->btn_led, KeQueryInterruptTime());
        if (++d->fpc_irq_seen == 1U) {
            if (d->gcc) reg_log_dword(L"ClkBlsp1Before", qrd(d->gcc, GCC_BLSP1_QUP1_SPI_CBCR));
        }
        reg_log_dword(L"FpcIrqSeen", d->fpc_irq_seen);
        reg_log_dword(L"FpcHomeTimeMs", (ULONG)(KeQueryInterruptTime() / 10000ULL));
        if (KeQueryInterruptTime() - d->disp_on_at < 20000000ULL) {
            /* Just after the display came on, Windows Hello may be about to take the sensor: this touch is
             * most likely meant for it. */
            op3_key_pulse_end(d);
            LONGLONG wait = -3000000LL;
            KeDelayExecutionThread(0 /* KernelMode */, 0, &wait);
        }
        if (d->stop_flag || op3_fpc_is_suppressed(d)) return;
        ULONG rc = 0xFFU;
        reg_log_dword(L"FpcStage", 7U);
        NTSTATUS st = op3_fpc_send(d, FPC_WAKE_SETUP, 0U, &rc, 0);
        if (op3_fpc_is_suppressed(d)) {
            /* Windows Hello acquired the sensor concurrently during this SMC — do NOT disable Home! */
            d->fpc_irq_ready = 0U;
            return;
        }
        d->fpc_quiet_until = KeQueryInterruptTime() + FPC_QUIET;    /* the finger is most likely still there */
        reg_log_dword(L"FpcRearmRc", NT_SUCCESS(st) ? rc : (ULONG)st);
        if (!NT_SUCCESS(st) || rc != 0U) {
            d->fpc_state = 3U;
            reg_log_dword(L"FpcStage", 0xEE07U);
            return;
        }
        reg_log_dword(L"FpcRearmCount", ++d->fpc_rearm_count);
        reg_log_dword(L"FpcStage", 2U);

        /* Publish Home only after the sensor transaction has finished and bio is still idle. */
        KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
        if (!d->fpc_bio_active &&
            (d->fpc_bio_cooldown_until == 0ULL || KeQueryInterruptTime() >= d->fpc_bio_cooldown_until) &&
            d->fpc_home_pending < QUEUE_SLOTS) {
            d->fpc_home_pending++;
        }
        KeReleaseSpinLock(&d->lock, old_irql);
        return;
    }
}

/* ---- USB peripheral: VBUS-valid for the DWC3 wrapper ----
 * The OP3 has no VBUS line into the HS PHY and QcUsbFnSsFilter leaves
 * UTMI_OTG_VBUS_VALID clear on the first start, so D+ is never pulled up, UFX
 * idles the controller and masks its interrupt (handoff 7.113). The bit now
 * follows the real PMI8994 USBIN state (op3_usb_vbus_pmi.inc.c); if the
 * charger peripheral cannot be found it falls back to the old keep-valid mode.
 */

static NTSTATUS op3_disp_power_cb(const GUID *guid, PVOID val, ULONG len, PVOID ctx) {
    (void)guid;
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)ctx;
    if (!d || !val || len < sizeof(ULONG)) return STATUS_SUCCESS;
    ULONG st = *(const ULONG *)val;
    ULONG on = (st != 0U) ? 1U : 0U; /* 1=On, 2=Dimmed -> active; 0=Off -> SensorSleep! */
    ULONG prev = d->display_on;
    d->display_on = on;
    __asm__ volatile("dsb sy" ::: "memory");
    if (on) {
        KeSetEvent(&d->disp_event, 0, 0);
    } else {
        KeClearEvent(&d->disp_event);
    }
    if (prev != on) {
        if (on) {
            d->disp_on_at = KeQueryInterruptTime();
            d->disp_wake_count++;
        }
        else    d->disp_sleep_count++;
    }
    return STATUS_SUCCESS;
}

static void op3_fpc_thread(PVOID ctx) {
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)ctx;
    /* Pin TrustZone fpctzapp SMC calls to CPU0 so secondary cores never stall. */
    ULONG old_affinity = KeSetSystemAffinityThreadEx(1U);
    reg_log_dword(L"FpcWorkerCpu", KeGetCurrentProcessorNumberEx(0));
    LONGLONG interval = -80000LL;         /* 8 ms active cadence */
    LONGLONG sleep_interval = -30000000LL; /* 3.0 s coarse sleep cadence for VBUS + alert slider */
    BOOLEAN fpc_sleeping = 0U;
    ULONG logged_disp_transitions = 0U;
    PVOID wait_objs[2];
    wait_objs[0] = &d->stop_event;
    wait_objs[1] = &d->disp_event;

    while (!d->stop_flag) {
        if (d->display_on == 0U) {
            if (!fpc_sleeping) {
                fpc_sleeping = 1U;
                op3_key_pulse_end(d);
                d->key_pulse = 0U;
                /* Put S1302 into SensorSleep and force button LEDs OFF before sleeping! */
                if (d->key_use_spb) {
                    (void)op3_spb_s1302_set_sleep(&d->s1302_spb, d->key_f01_ctrl, d->key_f01_data, 1U);
                } else if (d->key_qup) {
                    op3_ensure_blsp_clocks(d, 0);
                    (void)rmi_write_reg(d->key_qup, 0xFFU, 0U);
                    (void)rmi_write_reg(d->key_qup, (UCHAR)(d->key_f01_ctrl + 1U), 0x00U);
                    (void)rmi_write_reg(d->key_qup, d->key_f01_ctrl, 0x81U);
                }
                if (d->btn_led.ok) {
                    if (d->btn_led.is_on) {
                        (void)op3_btn_led_hw_set(&d->btn_led, 0U);
                        d->btn_led.is_on = 0U;
                    }
                    d->btn_led.off_deadline_100ns = 0ULL;
                }
            }
            /* Coarse 3 s VBUS + hardware alert-slider check only (0 TFA/I2C3, 0 FPC/SPI polling!) */
            op3_usb_vbus_pmi_tick(&d->usb_vbus);
            op3_slider_profile_tick(d);
            (void)KeWaitForMultipleObjects(2U, wait_objs, 1U /* WaitAny */, 0U, 0U, 0U, &sleep_interval, 0);
            continue;
        }
        if (fpc_sleeping) {
            fpc_sleeping = 0U;
            op3_usb_vbus_pmi_tick(&d->usb_vbus);
            if (d->key_use_spb) {
                (void)op3_spb_s1302_set_sleep(&d->s1302_spb, d->key_f01_ctrl, d->key_f01_data, 0U);
            } else if (d->key_qup) {
                UCHAR st[2];
                op3_ensure_blsp_clocks(d, 0);
                (void)qup_init(d->key_qup);
                (void)rmi_write_reg(d->key_qup, 0xFFU, 0U);
                (void)s1302_configure(d, st);
            }
            if (logged_disp_transitions < 8U) {
                logged_disp_transitions++;
                reg_log_dword(L"DispSleepCount", d->disp_sleep_count);
                reg_log_dword(L"DispWakeCount", d->disp_wake_count);
            }
        }

        { static ULONG ut; ULONG u = ut++ & 31U;
          if (u == 0U) op3_usb_vbus_pmi_tick(&d->usb_vbus);
          else if (u == 16U) {
              op3_slider_profile_tick(d);
          } }
        op3_key_pulse_tick(d);
        if (d->key_use_spb) {
            op3_poll_s1302_spb(d);
        }
        if (d->btn_led.ok) {
            BOOLEAN fpc_held = (!op3_fpc_is_suppressed(d) && d->fpc_irq && d->fpc_state == 1U &&
                                (d->fpc_irq[1] & 1U) != 0U &&
                                KeQueryInterruptTime() >= 350000000ULL);
            op3_btn_led_tick(&d->btn_led, KeQueryInterruptTime(), fpc_held);
        }
        if (d->fpc_irq && d->fpc_state != 3U) {
            op3_poll_fpc(d);
        }
        if (d->tfa_ok) {
            op3_tfa_poll(d);
        }
        if ((d->tfa_tick & 511U) == 250U && d->touch_frames != d->touch_logged_frames) {
            d->touch_logged_frames = d->touch_frames;
            op3_log_touch(d);
            reg_log_dword(L"IrqCount", d->irq_count);
        }
        KeDelayExecutionThread(0 /* KernelMode */, 0, &interval);
    }
    op3_key_pulse_end(d);
    KeRevertToUserAffinityThreadEx(old_affinity);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void op3_poll_thread(PVOID ctx) {
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)ctx;
    /* Run above normal worker threads so XAML/DWM/audio CPU bursts cannot delay touch across VSync,
     * and request finest OS clock tick (0.5-1.0 ms) ONLY while display is ON (dropped on screen-off!). */
    (void)KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);
    (void)ExSetTimerResolution(5000U, 1U);
    BOOLEAN timer_res_held = 1U;
    LONGLONG interval = -5000LL; /* 0.5 ms relative -> wakes on every 0.5-1.0 ms kernel clock tick */
    ULONG consecutive_active = 0U;
    PVOID wait_objs[2];
    wait_objs[0] = &d->stop_event;
    wait_objs[1] = &d->disp_event;

    d->touch_min_x = d->touch_min_y = 0xFFFFU;
    d->touch_max_x = d->touch_max_y = 0;
    d->touch_frames = d->touch_moves = d->touch_lifts = 0;
    d->touch_edges = d->touch_peak = d->touch_deferrals = 0;
    d->touch_retry = 0;
    d->scan_time_valid = 0;
    d->last_scan_time = 0;
    d->retry_scan_time = 0;
    op3_log_touch(d);
    reg_log_dword(L"Stage", 5);
    while (!d->stop_flag) {
        if (d->display_on == 0U) {
            /* Screen OFF: put S3718AR into SensorSleep, drop 0.5 ms global timer tick, wait at 0 Hz! */
            op3_ensure_blsp_clocks(d, 0);
            (void)rmi_write_reg(d->qup, 0xFFU, 0x00U);
            (void)rmi_write_reg(d->qup, (UCHAR)(d->f01_ctrl + 1U), 0x00U);
            (void)rmi_write_reg(d->qup, d->f01_ctrl, 0x81U /* Configured | SensorSleep */);
            mem_zero(d->prev, sizeof(d->prev));
            d->touch_retry = 0;
            d->scan_time_valid = 0;
            consecutive_active = 0U;
            if (timer_res_held) {
                (void)ExSetTimerResolution(5000U, 0U);
                timer_res_held = 0U;
            }
            (void)KeWaitForMultipleObjects(2U, wait_objs, 1U /* WaitAny */, 0U, 0U, 0U, 0 /* infinite */, 0);
            if (d->stop_flag) break;
            if (d->display_on != 0U) {
                if (!timer_res_held) {
                    (void)ExSetTimerResolution(5000U, 1U);
                    timer_res_held = 1U;
                }
                ULONG wake_rc = 0xFFU;
                ULONG wake_retries = 0U;
                UCHAR last_c0 = 0U;
                LONGLONG retry_wait = -100000LL; /* 10 ms backoff */
                for (ULONG att = 0; att < 8U && !d->stop_flag && d->display_on != 0U; ++att) {
                    ULONG rate = (att == 4U || att == 5U) ? QUP_I2C_CLK_100KHZ : QUP_I2C_CLK_400KHZ;
                    wake_retries = att;
                    op3_heal_touch_pins(d);
                    op3_ensure_blsp_clocks(d, 0);
                    if (qup_init_rate(d->qup, rate) != 0) {
                        wake_rc = 1U;
                    } else if (rmi_write_reg(d->qup, 0xFFU, 0x00U) != 0) {
                        wake_rc = 2U;
                    } else {
                        (void)s3718_configure_active(d);
                        UCHAR rb[2] = { 0, 0 };
                        if (rmi_read_reg(d->qup, d->f01_ctrl, rb, 2U) != 0) {
                            wake_rc = 3U;
                        } else {
                            last_c0 = rb[0];
                            /* S3718AR F01_CTRL0 reads back 0x04 (NOSLEEP_ON | Normal; bit 7 reads 0). */
                            if ((rb[0] & 0x07U) == 0x04U && (rb[1] & 0x04U) == 0x04U) {
                                UCHAR st[2] = { 0, 0 };
                                (void)rmi_read_reg(d->qup, d->f01_data, st, 2U);
                                wake_rc = 0U;
                                break;
                            }
                            wake_rc = 4U;
                        }
                    }
                    KeDelayExecutionThread(0 /* KernelMode */, 0, &retry_wait);
                }
                if (d->ts_wake_logged < 8U) {
                    d->ts_wake_logged++;
                    ULONG packed = (wake_rc & 0xFFU) |
                                   ((wake_retries & 0xFFU) << 8) |
                                   ((d->ts_pin_heals & 0xFFU) << 16) |
                                   ((ULONG)last_c0 << 24);
                    reg_log_dword(L"WakeSt", packed);
                }
            }
            continue;
        }

        /* TLMM GPIO125 IN_OUT is at offset +4, bit 0 = input level (0 = IRQ asserted) */
        BOOLEAN touch_pending = (d->tlmm125[1] & 1U) == 0U;
        if (touch_pending) {
            d->irq_count++;
        }
        if (touch_pending || d->touch_retry) {
            op3_process_touch(d, touch_pending);
        }
        /* Poll through a release even if the controller's IRQ edge was missed.
         * Legacy raw-MMIO S1302 runs here; Stage-2 SPB S1302 runs in op3_fpc_thread (PASSIVE_LEVEL). */
        if (d->key_qup && d->key_irq && !d->key_use_spb) {
            if (((d->key_irq[1] & 1U) == 0U) || d->s1302_keys != 0U || d->key_retry) {
                op3_process_keys(d);
            }
        }
        if (d->nav_hid_enabled) {
            op3_process_navigation(d);
        }
        /* Re-sample GPIO125 after reading F01_DATA: normally ATTN is now deasserted (high) so we
         * sleep immediately instead of doing a redundant spin, and cap back-to-back active drains
         * at 2 so a stuck-low IRQ line can never starve lower-priority threads at LOW_REALTIME_PRIORITY. */
        BOOLEAN still_asserted = ((d->tlmm125[1] & 1U) == 0U) && !d->touch_retry;
        if (still_asserted && consecutive_active < 2U) {
            consecutive_active++;
        } else {
            consecutive_active = 0U;
            KeDelayExecutionThread(0 /* KernelMode */, 0, &interval);
        }
    }
    if (timer_res_held) {
        (void)ExSetTimerResolution(5000U, 0U);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

#include "op3_ufs_wake.inc.c"

/* ---- WDM Dispatch Routines ---- */
static NTSTATUS op3_create_close(DEVICE_OBJECT *fdo, IRP *irp) {
    (void)fdo;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IofCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

static __attribute__((minsize)) NTSTATUS op3_internal_ioctl(DEVICE_OBJECT *fdo, IRP *irp) {
    HID_DEVICE_EXTENSION *hext = (HID_DEVICE_EXTENSION *)fdo->DeviceExtension;
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)hext->MiniDeviceExtension;
    IO_STACK_LOCATION *sl = irp->CurrentStackLocation;
    ULONG code = sl->Parameters.DeviceIoControl.IoControlCode;
    ULONG out_len = sl->Parameters.DeviceIoControl.OutputBufferLength;
    NTSTATUS status = STATUS_SUCCESS;
    ULONG info = 0;

    switch (code) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR: {
        d->ioctl_mask |= 1U;
        if (out_len < sizeof(HID_DESCRIPTOR) || !irp->UserBuffer) {
            status = STATUS_BUFFER_TOO_SMALL;
        } else {
            HID_DESCRIPTOR hd;
            hd.bLength = sizeof(HID_DESCRIPTOR);
            hd.bDescriptorType = 0x21U;
            hd.bcdHID = 0x0111U;
            hd.bCountry = 0U;
            hd.bNumDescriptors = 1U;
            hd.bReportType = 0x22U;
            hd.wReportLength = (USHORT)(sizeof(g_report_desc)
                + (d->nav_hid_enabled ? sizeof(g_key_report_desc) : 0U)
                );
            mem_copy(irp->UserBuffer, &hd, sizeof(hd));
            info = sizeof(hd);
        }
        break;
    }
    case IOCTL_HID_GET_REPORT_DESCRIPTOR: {
        d->ioctl_mask |= 2U;
        ULONG key_len = d->nav_hid_enabled ? (ULONG)sizeof(g_key_report_desc) : 0U;
        ULONG descriptor_len = (ULONG)sizeof(g_report_desc) + key_len;
        if (out_len < descriptor_len || !irp->UserBuffer) {
            status = STATUS_BUFFER_TOO_SMALL;
        } else {
            ULONG off = 0U;
            mem_copy((UCHAR *)irp->UserBuffer + off, g_report_desc, (ULONG)sizeof(g_report_desc));
            off += (ULONG)sizeof(g_report_desc);
            if (key_len) {
                mem_copy((UCHAR *)irp->UserBuffer + off, g_key_report_desc, key_len);
                off += key_len;
            }
            info = descriptor_len;
        }
        break;
    }
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        d->ioctl_mask |= 4U;
        if (out_len < sizeof(HID_DEVICE_ATTRIBUTES) || !irp->UserBuffer) {
            status = STATUS_BUFFER_TOO_SMALL;
        } else {
            HID_DEVICE_ATTRIBUTES attr;
            mem_zero(&attr, sizeof(attr));
            attr.Size = sizeof(HID_DEVICE_ATTRIBUTES);
            attr.VendorID = 0x06CBU;  /* Synaptics */
            attr.ProductID = 0x3718U; /* S3718AR */
            attr.VersionNumber = 0x0001U;
            mem_copy(irp->UserBuffer, &attr, sizeof(attr));
            info = sizeof(attr);
        }
        break;
    }
    case IOCTL_HID_GET_FEATURE: {
        if ((d->ioctl_mask & 8U) == 0U) {
            d->ioctl_mask |= 8U;
            reg_log_dword(L"IoctlMask", d->ioctl_mask);
        }
        HID_XFER_PACKET *pkt = (HID_XFER_PACKET *)irp->UserBuffer;
        if (!pkt || !pkt->reportBuffer || pkt->reportBufferLen < 2U) {
            status = STATUS_BUFFER_TOO_SMALL;
        } else if (pkt->reportId == 2U) {
            pkt->reportBuffer[0] = 2U;
            pkt->reportBuffer[1] = (UCHAR)MAX_FINGERS;
            info = 2U;
        } else if (pkt->reportId == 4U && d->nav_hid_enabled) {
            pkt->reportBuffer[0] = 4U;
            pkt->reportBuffer[1] = (UCHAR)d->key_enable;
            info = 2U;
        } else {
            status = STATUS_NOT_SUPPORTED;
        }
        break;
    }
    case IOCTL_HID_SET_FEATURE: {
        if ((d->ioctl_mask & 32U) == 0U) {
            d->ioctl_mask |= 32U;
            reg_log_dword(L"IoctlMask", d->ioctl_mask);
        }
        const HID_XFER_PACKET *pkt = (const HID_XFER_PACKET *)irp->UserBuffer;
        if (!d->nav_hid_enabled || !pkt || pkt->reportId != 4U) {
            status = STATUS_NOT_SUPPORTED;
        } else if (!pkt->reportBuffer || pkt->reportBufferLen < 2U) {
            status = STATUS_BUFFER_TOO_SMALL;
        } else {
            d->key_enable = pkt->reportBuffer[1] & 7U;
            op3_btn_led_set_enabled(&d->btn_led, d->key_enable != 0U);
            reg_log_dword(L"KeyEnable", d->key_enable);
            info = 2U;
        }
        break;
    }
    case IOCTL_HID_READ_REPORT: {
        if ((d->ioctl_mask & 16U) == 0U) {
            d->ioctl_mask |= 16U;
            reg_log_dword(L"IoctlMask", d->ioctl_mask);
        }
        KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
        if(d->stop_flag) {
            KeReleaseSpinLock(&d->lock,old_irql);
            status=STATUS_DEVICE_NOT_CONNECTED;break;
        }
        if (d->ring_tail != d->ring_head) {
            ULONG copy_len = (out_len < REPORT_BYTES) ? out_len : REPORT_BYTES;
            if (irp->UserBuffer && copy_len > 0) {
                mem_copy(irp->UserBuffer, d->ring[d->ring_tail], copy_len);
            }
            d->ring_tail = (d->ring_tail + 1U) & (QUEUE_SLOTS - 1U);
            KeReleaseSpinLock(&d->lock, old_irql);
            irp->IoStatus.Status = STATUS_SUCCESS;
            irp->IoStatus.Information = copy_len;
            IofCompleteRequest(irp, 0);
            return STATUS_SUCCESS;
        }
        ULONG next_head = (d->pending_head + 1U) & (PENDING_IRP_SLOTS - 1U);
        if (next_head == d->pending_tail) {
            KeReleaseSpinLock(&d->lock, old_irql);
            irp->IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
            irp->IoStatus.Information = 0;
            IofCompleteRequest(irp, 0);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        KIRQL cancel_irql;
        IoAcquireCancelSpinLock(&cancel_irql);
        if (irp->Cancel) {
            IoReleaseCancelSpinLock(cancel_irql);
            KeReleaseSpinLock(&d->lock, old_irql);
            irp->IoStatus.Status = STATUS_CANCELLED;
            irp->IoStatus.Information = 0;
            IofCompleteRequest(irp, 0);
            return STATUS_CANCELLED;
        }
        irp->CancelRoutine = op3_cancel_read;
        sl->Control |= SL_PENDING_RETURNED;
        if(d->pending_outstanding++==0U)KeClearEvent(&d->pending_drained);
        d->pending_irps[d->pending_head] = irp;
        d->pending_head = next_head;
        IoReleaseCancelSpinLock(cancel_irql);
        KeReleaseSpinLock(&d->lock, old_irql);
        return STATUS_PENDING;
    }
    case IOCTL_HID_ACTIVATE_DEVICE:
        op3_btn_led_set_enabled(&d->btn_led, (d->key_enable != 0U) || !d->nav_hid_enabled);
        status = STATUS_SUCCESS;
        info = 0;
        break;
    case IOCTL_HID_DEACTIVATE_DEVICE:
        op3_btn_led_set_enabled(&d->btn_led, 0U);
        status = STATUS_SUCCESS;
        info = 0;
        break;
    default:
        status = STATUS_NOT_SUPPORTED;
        info = 0;
        break;
    }

    irp->IoStatus.Status = status;
    irp->IoStatus.Information = info;
    IofCompleteRequest(irp, 0);
    return status;
}

static NTSTATUS op3_sync_complete(DEVICE_OBJECT *fdo, IRP *irp, PVOID ctx) {
    (void)fdo;
    (void)irp;
    KeSetEvent((KEVENT *)ctx, 0, 0);
    return STATUS_MORE_PROCESSING_REQ;
}

static void op3_release_keys(OP3_DEV_EXT *d) {
    op3_spb_s1302_close(&d->s1302_spb);
    d->key_use_spb = 0U;
    d->nav_hid_enabled = 0U;
    if (d->fpc_bio_cb_reg) {
        ExUnregisterCallback(d->fpc_bio_cb_reg);
        d->fpc_bio_cb_reg = 0;
    }
    if (d->fpc_bio_cb_obj) {
        ObfDereferenceObject(d->fpc_bio_cb_obj);
        d->fpc_bio_cb_obj = 0;
    }
    if (d->fpc_fo) {
        ObfDereferenceObject(d->fpc_fo);
        d->fpc_fo = 0;
        d->fpc_dev = 0;
    }
    if (d->fpc_irq) {
        MmUnmapIoSpace((PVOID)d->fpc_irq, 0x1000U);
        d->fpc_irq = 0;
    }
    if (d->key_irq) {
        MmUnmapIoSpace((PVOID)d->key_irq, 0x1000U);
        d->key_irq = 0;
    }
    if (d->key_qup) {
        MmUnmapIoSpace((PVOID)d->key_qup, d->key_qup_size);
        d->key_qup = 0;
    }
}

static void op3_start_fpc(OP3_DEV_EXT *d) {
    d->fpc_irq = MmMapIoSpaceEx(FPC_TLMM_PHYS, 0x1000U, 0x202U /* Read-only, uncached */);
    d->fpc_fo = 0;
    d->fpc_dev = 0;
    d->fpc_state = 0;
    d->fpc_tick = d->fpc_tries = d->fpc_home_count = 0;
    d->fpc_irq_seen = d->fpc_rearm_count = 0;
    d->fpc_home_pending = 0;
    d->fpc_home_release_at = 0;
    d->fpc_stuck_since = d->fpc_quiet_until = 0;
    d->fpc_recover_count = d->fpc_retries = 0;
    d->fpc_down = 0;
    d->fpc_irq_ready = 0;
    d->fpc_bio_active = 0;
    d->fpc_bio_cooldown_until = 0;
    d->fpc_bio_suppress_count = 0;
    if (!d->fpc_bio_cb_obj) {
        UNICODE_STRING cb_name;
        OBJECT_ATTRIBUTES cb_oa;
        RtlInitUnicodeString(&cb_name, L"\\Callback\\Op3FpcBioActive");
        mem_zero(&cb_oa, sizeof(cb_oa));
        cb_oa.Length = (ULONG)sizeof(cb_oa);
        cb_oa.ObjectName = &cb_name;
        cb_oa.Attributes = 0x00000050U; /* OBJ_CASE_INSENSITIVE | OBJ_PERMANENT (verified ntoskrnl!0x8387E8) */
        if (NT_SUCCESS(ExCreateCallback(&d->fpc_bio_cb_obj, &cb_oa, 1U, 1U)) && d->fpc_bio_cb_obj) {
            d->fpc_bio_cb_reg = ExRegisterCallback(d->fpc_bio_cb_obj, op3_fpc_bio_callback, d);
        }
    }
    reg_log_dword(L"FpcStage", 0);
    if (d->fpc_irq) {
        d->nav_hid_enabled = 1U;
        if (d->key_enable == 0U) d->key_enable = 7U;
    }
}

static void op3_start_keys_spb(OP3_DEV_EXT *d, ULONG id_low, ULONG id_high) {
    mem_zero(&d->s1302_spb, sizeof(d->s1302_spb));
    d->s1302_spb.id_low = id_low;
    d->s1302_spb.id_high = id_high;
    d->s1302_spb.has_conn = 1U;
    d->key_qup = 0;
    d->key_qup_size = 0;
    d->key_irq = MmMapIoSpaceEx(KEY_TLMM_PHYS, 0x1000U, 0x202U /* Read-only, uncached */);
    d->key_errors = d->key_spb_errors = d->key_last = d->key_seen = d->s1302_keys = 0;
    d->key_reports = 0;
    d->key_enable = 7U;
    d->key_retry = 1U;
    d->key_use_spb = 1U;
    d->nav_hid_enabled = 1U;

    int status = -4;
    if (d->key_irq) {
        NTSTATUS ost = op3_spb_s1302_open(&d->s1302_spb);
        if (NT_SUCCESS(ost)) {
            status = op3_spb_s1302_init_chip(&d->s1302_spb, &d->key_f01_ctrl, &d->key_f01_data);
        } else {
            /* Keep key_use_spb=1 so op3_fpc_thread retries lazily once I2C8 finishes starting. */
            status = (int)ost;
        }
    }
    reg_log_dword(L"KeyInitRc", (ULONG)status);
    reg_log_dword(L"KeySeen", 0);
    reg_log_dword(L"KeyLast", 0);
    reg_log_dword(L"KeyReports", 0);
}

static void op3_start_keys(OP3_DEV_EXT *d, ULONG length) {
    d->key_qup_size = length;
    d->key_qup = MmMapIoSpaceEx(KEY_QUP_PHYS, length, PAGE_READWRITE_NOCACHE);
    d->key_irq = MmMapIoSpaceEx(KEY_TLMM_PHYS, 0x1000U, 0x202U /* Read-only, uncached */);
    d->key_errors = d->key_spb_errors = d->key_last = d->key_seen = d->s1302_keys = 0;
    d->key_retry = 1;
    d->key_reports = 0;
    int status = (d->key_qup && d->key_irq) ? s1302_init(d) : -4;
    reg_log_dword(L"KeyInitRc", (ULONG)status);
    reg_log_dword(L"KeySeen", 0);
    reg_log_dword(L"KeyLast", 0);
    reg_log_dword(L"KeyReports", 0);
    if (status == 0) {
        d->nav_hid_enabled = 1U;
    } else {
        if (d->key_irq) { MmUnmapIoSpace((PVOID)d->key_irq, 0x1000U); d->key_irq = 0; }
        if (d->key_qup) { MmUnmapIoSpace((PVOID)d->key_qup, d->key_qup_size); d->key_qup = 0; }
    }
}

static __attribute__((aligned(32),minsize)) void op3_stop_hw(OP3_DEV_EXT *d) {
    KIRQL stop_irql=KeAcquireSpinLockRaiseToDpc(&d->lock);
    d->stop_flag=1; /* New HID read cannot race the pending drain below. */
    KeReleaseSpinLock(&d->lock,stop_irql);
    d->display_on=1U;
    KeSetEvent(&d->stop_event,0,0);
    KeSetEvent(&d->disp_event,0,0);
    op3_unreg_power(&d->disp_cb_handle);
    op3_worker_join(&d->touch_worker);
    op3_worker_join(&d->fpc_worker);
    IRP *cancel_irps[PENDING_IRP_SLOTS];
    ULONG n_cancel = 0;
    KIRQL old_irql = KeAcquireSpinLockRaiseToDpc(&d->lock);
    while (n_cancel < PENDING_IRP_SLOTS) {
        IRP *irp = op3_pop_pending_irp_locked(d);
        if (!irp) break;
        cancel_irps[n_cancel++] = irp;
    }
    d->ring_head = d->ring_tail = 0;
    mem_zero(d->prev, sizeof(d->prev));
    KeReleaseSpinLock(&d->lock, old_irql);
    for (ULONG i = 0; i < n_cancel; ++i) {
        cancel_irps[i]->IoStatus.Status = STATUS_DEVICE_NOT_CONNECTED;
        cancel_irps[i]->IoStatus.Information = 0;
        IofCompleteRequest(cancel_irps[i], 0);
        op3_read_done(d);
    }
    op3_wait_proven(&d->pending_drained); /* includes cancelled reads popped but not yet completed */
    /* Signal is set while the final callback still holds d->lock. Gate closed,
     * PnP serialized, wait for that final release before freeing shared context. */
    KIRQL done_irql=KeAcquireSpinLockRaiseToDpc(&d->lock);
    KeReleaseSpinLock(&d->lock,done_irql);
    op3_ufs_wake_stop();
    op3_btn_led_stop(&d->btn_led);
    op3_usb_vbus_pmi_stop(&d->usb_vbus); /* after fpc thread join above */
    op3_tristate_slider_stop(&d->slider);
    op3_release_keys(d);
    if (d->tfa_qup) {
        MmUnmapIoSpace((PVOID)d->tfa_qup, 0x1000U);
        d->tfa_qup = 0;
        d->tfa_ok = 0;
    }
    if (d->gcc) {
        MmUnmapIoSpace((PVOID)d->gcc, GCC_SIZE);
        d->gcc = 0;
    }
    if (d->qup) {
        MmUnmapIoSpace((PVOID)d->qup, d->qup_size);
        d->qup = 0;
    }
    if (d->tlmm125) {
        MmUnmapIoSpace((PVOID)d->tlmm125, d->tlmm_size);
        d->tlmm125 = 0;
    }
}

static __attribute__((minsize)) NTSTATUS op3_pnp(DEVICE_OBJECT *fdo, IRP *irp) {
    HID_DEVICE_EXTENSION *hext = (HID_DEVICE_EXTENSION *)fdo->DeviceExtension;
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)hext->MiniDeviceExtension;
    IO_STACK_LOCATION *sl = irp->CurrentStackLocation;
    UCHAR mn = sl->MinorFunction;

    if (mn == IRP_MN_START_DEVICE) {
        reg_log_dword(L"Stage", 3);
        KEVENT ev;
        KeInitializeEvent(&ev, 0 /* NotificationEvent */, 0);
        io_copy_stack_to_next(irp);
        io_set_completion(irp, op3_sync_complete, &ev);
        NTSTATUS st = IofCallDriver(hext->NextDeviceObject, irp);
        if (st == STATUS_PENDING) {
            op3_wait_proven(&ev);
            st = irp->IoStatus.Status;
        }
        if (NT_SUCCESS(st)) {
            ULONGLONG qup_phys = QUP_PHYS_DEFAULT;
            ULONGLONG tlmm_phys = TLMM_PHYS_DEFAULT;
            ULONG qup_len = 0x1000U, tlmm_len = 0x1000U;
            ULONG key_len = 0;
            BOOLEAN spb_has_conn = 0U;
            ULONG spb_id_low = 0U, spb_id_high = 0U;
            CM_RESOURCE_LIST *rl = (CM_RESOURCE_LIST *)sl->Parameters.StartDevice.AllocatedResourcesTrans;
            if (rl && rl->Count > 0) {
                ULONG found = 0;
                for (ULONG i = 0; i < rl->List[0].Count; ++i) {
                    CM_PARTIAL_RESOURCE_DESCRIPTOR *rd = &rl->List[0].PartialDescriptors[i];
                    if (rd->Type == 3 /* CmResourceTypeMemory */) {
                        /* GPIO125 and GPIO132 belong to GIO0, outside these QUP resources. */
                        if (rd->u.Generic.Start == KEY_QUP_PHYS) {
                            key_len = rd->u.Generic.Length;
                        } else if (found++ == 0U) {
                            qup_phys = rd->u.Generic.Start;
                            qup_len = rd->u.Generic.Length;
                        }
                    } else if (rd->Type == OP3_SPB_CM_RES_TYPE_CONNECTION &&
                               rd->u.Connection.Class == OP3_SPB_CONN_CLASS_SERIAL &&
                               rd->u.Connection.Type == OP3_SPB_CONN_TYPE_SERIAL_I2C &&
                               !spb_has_conn) {
                        spb_id_low = rd->u.Connection.IdLowPart;
                        spb_id_high = rd->u.Connection.IdHighPart;
                        spb_has_conn = 1U;
                    }
                }
            }
            d->qup = (volatile ULONG *)MmMapIoSpaceEx(qup_phys, qup_len, PAGE_READWRITE_NOCACHE);
            d->qup_size = qup_len;
            d->tlmm125 = (volatile ULONG *)MmMapIoSpaceEx(tlmm_phys, tlmm_len, PAGE_READWRITE_NOCACHE);
            d->tlmm_size = tlmm_len;
            d->gcc = (volatile ULONG *)MmMapIoSpaceEx(GCC_PHYS, GCC_SIZE, PAGE_READWRITE_NOCACHE);
            d->clk_heals = 0;
            if (!d->qup || !d->tlmm125) {
                st = STATUS_INSUFFICIENT_RESOURCES;
            } else {
                op3_ensure_blsp_clocks(d, 0);
                int r = s3718_init(d);
                reg_log_dword(L"InitRc", (ULONG)r);
                if (r == 0) {
                    reg_log_dword(L"Stage", 4);
                    d->zoom_footer = op3_is_oobe_zoom();
                    reg_log_dword(L"OobeFooterZoom", d->zoom_footer);
                    if (spb_has_conn && key_len == 0U) {
                        reg_log_dword(L"KeyTransport", 2U);
                        op3_start_keys_spb(d, spb_id_low, spb_id_high);
                    } else if (key_len >= 0x1000U) {
                        reg_log_dword(L"KeyTransport", 1U);
                        op3_start_keys(d, key_len);
                    } else {
                        reg_log_dword(L"KeyTransport", 0U);
                    }
                    op3_start_fpc(d);
                    op3_tfa_init(d);
                    op3_btn_led_init(&d->btn_led);
                    op3_usb_vbus_pmi_init(&d->usb_vbus, hext->NextDeviceObject);
                    d->slider_applied = d->slider_target = d->slider_tries = 0U;
                    (void)op3_tristate_slider_init(&d->slider);
                    KIRQL start_irql=KeAcquireSpinLockRaiseToDpc(&d->lock);
                    d->stop_flag = 0;
                    KeReleaseSpinLock(&d->lock,start_irql);
                    d->display_on = 1U;
                    KeClearEvent(&d->stop_event);
                    KeSetEvent(&d->disp_event, 0, 0);
                    if (!d->disp_cb_handle) {
                        NTSTATUS dst = PoRegisterPowerSettingCallback(
                            fdo, &g_guid_console_display_state, op3_disp_power_cb, d, &d->disp_cb_handle);
                        reg_log_dword(L"DispCbRc", (ULONG)dst);
                    }
                    st=op3_worker_start(&d->touch_worker,op3_poll_thread,d);
                    if (NT_SUCCESS(st) && (d->fpc_irq || d->tfa_qup || d->btn_led.ok || d->usb_vbus.inited || d->slider.ok || d->key_use_spb)) {
                        st=op3_worker_start(&d->fpc_worker,op3_fpc_thread,d);
                    }
                    if (NT_SUCCESS(st)) op3_ufs_wake_start(d);
                } else {
                    st = STATUS_DEVICE_NOT_CONNECTED;
                }
            }
            if (!NT_SUCCESS(st)) {
                op3_stop_hw(d);
            }
        }
        irp->IoStatus.Status = st;
        irp->IoStatus.Information = 0;
        IofCompleteRequest(irp, 0);
        return st;
    }

    if (mn == IRP_MN_REMOVE_DEVICE || mn == IRP_MN_STOP_DEVICE || mn == IRP_MN_SURPRISE_REMOVAL) {
        op3_stop_hw(d);
        irp->IoStatus.Status = STATUS_SUCCESS;
    } else if (mn == IRP_MN_QUERY_STOP_DEVICE || mn == IRP_MN_QUERY_REMOVE_DEVICE ||
               mn == IRP_MN_CANCEL_STOP_DEVICE || mn == IRP_MN_CANCEL_REMOVE_DEVICE) {
        irp->IoStatus.Status = STATUS_SUCCESS;
    }
    io_skip_stack(irp);
    return IofCallDriver(hext->NextDeviceObject, irp);
}

static NTSTATUS op3_power(DEVICE_OBJECT *fdo, IRP *irp) {
    HID_DEVICE_EXTENSION *hext = (HID_DEVICE_EXTENSION *)fdo->DeviceExtension;
    PoStartNextPowerIrp(irp);
    io_skip_stack(irp);
    return PoCallDriver(hext->NextDeviceObject, irp);
}

static NTSTATUS op3_sysctl(DEVICE_OBJECT *fdo, IRP *irp) {
    HID_DEVICE_EXTENSION *hext = (HID_DEVICE_EXTENSION *)fdo->DeviceExtension;
    io_skip_stack(irp);
    return IofCallDriver(hext->NextDeviceObject, irp);
}

static NTSTATUS op3_add_device(DRIVER_OBJECT *drv, DEVICE_OBJECT *fdo) {
    (void)drv;
    HID_DEVICE_EXTENSION *hext = (HID_DEVICE_EXTENSION *)fdo->DeviceExtension;
    OP3_DEV_EXT *d = (OP3_DEV_EXT *)hext->MiniDeviceExtension;
    mem_zero(d, sizeof(*d));
    d->fdo = fdo;
    KeInitializeSpinLock(&d->lock);
    KeInitializeEvent(&d->stop_event, 0, 0);
    KeInitializeEvent(&d->pending_drained,0,1);
    d->stop_flag=1U;
    KeInitializeEvent(&d->disp_event, 0, 1);
    d->display_on = 1U;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    reg_log_dword(L"Stage", 2);
    return STATUS_SUCCESS;
}

static void op3_unload(DRIVER_OBJECT *drv) {
    (void)drv;
}

#ifdef OP3_TOUCH_FORCE_BUGCHECK
__declspec(dllimport) void KeBugCheckEx(ULONG, ULONG, ULONG, ULONG, ULONG);
#endif

NTSTATUS DriverEntry(DRIVER_OBJECT *drv, UNICODE_STRING *reg) {
    reg_log_dword(L"Stage", 1);
#ifdef OP3_TOUCH_FORCE_BUGCHECK
    /* Positive control for the shim's bug-check display (OP3_BUGCHECK_SHOW). */
    KeBugCheckEx(0xE2U, 0x0F3C0001U, 0x11223344U, 0x55667788U, 0x99AABBCCU);
#endif

    drv->MajorFunction[IRP_MJ_CREATE] = op3_create_close;
    drv->MajorFunction[IRP_MJ_CLOSE] = op3_create_close;
    drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = op3_internal_ioctl;
    drv->MajorFunction[IRP_MJ_PNP] = op3_pnp;
    drv->MajorFunction[IRP_MJ_POWER] = op3_power;
    drv->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = op3_sysctl;
    drv->DriverExtension->AddDevice = op3_add_device;
    drv->DriverUnload = op3_unload;

    HID_MINIDRIVER_REGISTRATION hreg;
    mem_zero(&hreg, sizeof(hreg));
    hreg.Revision = 1U; /* HID_REVISION */
    hreg.DriverObject = drv;
    hreg.RegistryPath = reg;
    hreg.DeviceExtensionSize = sizeof(OP3_DEV_EXT);
    hreg.DevicesArePolled = 0U;

    NTSTATUS st = HidRegisterMinidriver(&hreg);
    /* storport may still be running one of the UFS hooks (or hold its address) after REMOVE, and nothing
     * can tell when it is done. So the image stays loaded until shutdown: no DriverUnload, no unload.
     * After the registration, because hidclass puts its own routine there (hidclass!0x22ca8). */
    if (NT_SUCCESS(st)) drv->DriverUnload = 0;
    return st;
}
