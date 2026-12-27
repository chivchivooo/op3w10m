/*
 * op3fpcwbdi_abi.h — Shared, host-testable ARM32 Windows 10 Mobile (10.0.14393.953)
 * Stage-1 + Stage-2 WBDI / WBF + HP 0x00442014 <-> OP3 QcTrEE fpctzapp.mbn
 * protocol translator & crypto/state helpers for OnePlus 3 (MSM8996 / FPC1020-1245).
 *
 * 100% binary-verified against retail W10M 10.0.14393.953 MainOS & OP3 stock TZ binaries:
 *   - wbiosrvc.dll            (0x1002f4a0..0x1002f648, 0x1004a64c..0x1004a700, 0x10068390)
 *   - FpcSensorAdapter.dll    (0x10002380 StartCapture, 0x100026e4 FinishCapture, 0x10002ba0)
 *   - FpcEngineAdapter.dll    (vtable 0x10013020; all 21 IOCTL 0x00442014 call sites)
 *   - winbiosensoradapter.dll (0x10001620..0x10001686, 0x10002060..0x100020cc)
 *   - fpc_wbdi.dll            (0x100026b2..0x10002ba4, 0x10004acc..0x10005026)
 *   - QcTree8996.bypass4_cpu0.sys (0x40bb74 TzAppSend req+resp copyback; 0x00568004)
 *   - op3_fpctzapp.mbn        (tbh @ 0x311a, 0x4380, 0x4440, 0x44ec, 0x4604, 0x47ec,
 *                              0x48d0, 0x4d64, 0x529c, 0x546c, 0x56c8, 0x5758, 0x57b0,
 *                              0x5be8, 0x5dd0, 0x6700, 0x6a40, 0x7a74, 0x7ee0, 0x82c4, 0x8514)
 *   - OP3 backup/tz.img       (CHmac_invoke 0xb026018, 0xb0ae14c..0xb0ae30c key_len==0 proof)
 */

#ifndef OP3FPCWBDI_ABI_H
#define OP3FPCWBDI_ABI_H

#include <stdint.h>

typedef int32_t  OP3F_NTSTATUS;
typedef int32_t  OP3F_HRESULT;
typedef uint8_t  OP3F_BOOLEAN;
typedef uint8_t  OP3F_UCHAR;
typedef uint16_t OP3F_USHORT;
typedef uint16_t OP3F_WCHAR;
typedef uint32_t OP3F_ULONG;
typedef int32_t  OP3F_LONG;
typedef uint64_t OP3F_ULONGLONG;
typedef int64_t  OP3F_LONGLONG;

#define OP3F_STATUS_SUCCESS                 ((OP3F_NTSTATUS)0x00000000L)
#define OP3F_STATUS_PENDING                 ((OP3F_NTSTATUS)0x00000103L)
#define OP3F_STATUS_UNSUCCESSFUL            ((OP3F_NTSTATUS)0xC0000001L)
#define OP3F_STATUS_INVALID_PARAMETER       ((OP3F_NTSTATUS)0xC000000DL)
#define OP3F_STATUS_NO_SUCH_DEVICE          ((OP3F_NTSTATUS)0xC000000EL)
#define OP3F_STATUS_INVALID_DEVICE_REQUEST  ((OP3F_NTSTATUS)0xC0000010L)
#define OP3F_STATUS_BUFFER_TOO_SMALL        ((OP3F_NTSTATUS)0xC0000023L)
#define OP3F_STATUS_INSUFFICIENT_RESOURCES  ((OP3F_NTSTATUS)0xC000009AL)
#define OP3F_STATUS_DEVICE_NOT_CONNECTED    ((OP3F_NTSTATUS)0xC000009DL)
#define OP3F_STATUS_NOT_SUPPORTED           ((OP3F_NTSTATUS)0xC00000BBL)
#define OP3F_STATUS_CANCELLED               ((OP3F_NTSTATUS)0xC0000120L)
#define OP3F_STATUS_IO_DEVICE_ERROR         ((OP3F_NTSTATUS)0xC0000185L)

#define OP3F_S_OK                           ((OP3F_HRESULT)0x00000000L)
#define OP3F_E_NOTIMPL                      ((OP3F_HRESULT)0x80004001L)
#define OP3F_WINBIO_E_CANCELED              ((OP3F_HRESULT)0x80098004L)
#define OP3F_WINBIO_E_BAD_CAPTURE           ((OP3F_HRESULT)0x80098008L)
#define OP3F_WINBIO_E_DEVICE_FAILURE        ((OP3F_HRESULT)0x8009800BL)
#define OP3F_WINBIO_E_UNSUPPORTED_PURPOSE   ((OP3F_HRESULT)0x8009800EL)

/* ---- Standard WBDI IOCTL codes (FILE_DEVICE_BIOMETRIC = 0x44, METHOD_BUFFERED = 0) ---- */
#define OP3F_IOCTL_BIOMETRIC_GET_ATTRIBUTES           0x00440004U
#define OP3F_IOCTL_BIOMETRIC_RESET                    0x00440008U
#define OP3F_IOCTL_BIOMETRIC_CALIBRATE                0x0044000CU
#define OP3F_IOCTL_BIOMETRIC_GET_SENSOR_STATUS        0x00440010U
#define OP3F_IOCTL_BIOMETRIC_CAPTURE_DATA             0x00440014U
#define OP3F_IOCTL_BIOMETRIC_UPDATE_FIRMWARE          0x00440018U
#define OP3F_IOCTL_BIOMETRIC_GET_SUPPORTED_ALGORITHMS 0x0044001CU
#define OP3F_IOCTL_BIOMETRIC_GET_INDICATOR            0x00440020U
#define OP3F_IOCTL_BIOMETRIC_SET_INDICATOR            0x00440024U

/* Stage-1/2 OnePlus 3 Vendor Probe & Serialized QSEE TA Proxy IOCTLs (FILE_DEVICE_BIOMETRIC) */
#define OP3F_IOCTL_OP3FPC_GET_PROBE_INFO              0x00442040U
#define OP3F_IOCTL_OP3FPC_SEND_TA_CMD                 0x00442044U

/* Retail HP FpcSensorAdapter/FpcEngineAdapter bridge IOCTL (Stage-2 live translator!) */
#define OP3F_IOCTL_HP_FPC_TZ_BRIDGE                   0x00442014U

/* ---- Windows Biometric Framework (WBF) Constants (binary-verified in wbiosrvc/fpc_wbdi) ---- */
#define OP3F_WINBIO_WBDI_MAJOR_VERSION      1U
#define OP3F_WINBIO_WBDI_MINOR_VERSION      0U
#define OP3F_WINBIO_TYPE_FINGERPRINT        0x00000008U
#define OP3F_WINBIO_FP_SENSOR_SUBTYPE_TOUCH 0x00000002U /* verified fpc_wbdi!0x10004ade */
#define OP3F_WINBIO_CAPABILITY_SENSOR       0x00000001U
#define OP3F_WINBIO_CAPABILITY_SECURE       0x00000100U
#define OP3F_WINBIO_ANSI_381_FORMAT_OWNER   0x001BU     /* verified fpc_wbdi!0x10004b88 */
#define OP3F_WINBIO_ANSI_381_FORMAT_TYPE    0x0401U     /* verified fpc_wbdi!0x10004b8a */

#define OP3F_WINBIO_SENSOR_UNKNOWN          0U
#define OP3F_WINBIO_SENSOR_ACCEPT           1U          /* FpcSensorAdapter!0x10002798 capture OK */
#define OP3F_WINBIO_SENSOR_REJECT           2U          /* FpcSensorAdapter!0x100027a0 bad capture */
#define OP3F_WINBIO_SENSOR_BUSY             1U          /* GetSensorStatus context */
#define OP3F_WINBIO_SENSOR_NOT_CALIBRATED   2U          /* GetSensorStatus context */
#define OP3F_WINBIO_SENSOR_READY            3U          /* verified fpc_wbdi!0x10004eb4 */
#define OP3F_WINBIO_SENSOR_FAILURE          6U          /* verified FpcSensorAdapter!0x1000286C -> 0x8009800F (4=BUSY) */

#define OP3F_WINBIO_FP_POOR_QUALITY         7U          /* FpcEngineAdapter!0x1000533e */
#define OP3F_WINBIO_INDICATOR_ON            1U
#define OP3F_WINBIO_INDICATOR_OFF           2U
#define OP3F_WINBIO_MAX_STRING_LEN          256U

/* ---- Binary-verified ARM32 WBDI Payload Structures ---- */
typedef struct {
    OP3F_ULONG MajorVersion;
    OP3F_ULONG MinorVersion;
} OP3F_WINBIO_VERSION;

typedef struct {
    OP3F_USHORT Owner;
    OP3F_USHORT Type;
} OP3F_WINBIO_REGISTERED_FORMAT;

typedef struct {
    OP3F_ULONG Size;
    OP3F_ULONG Offset;
} OP3F_WINBIO_DATA;

/* Exact 0x62C (1,580) bytes — verified in wbiosrvc!0x1002f54c & fpc_wbdi!0x10004b2e */
typedef struct {
    OP3F_ULONG                    PayloadSize;                              /* +0x000 = 0x62C */
    OP3F_HRESULT                  WinBioHresult;                            /* +0x004 */
    OP3F_WINBIO_VERSION           WinBioVersion;                            /* +0x008 */
    OP3F_ULONG                    SensorType;                               /* +0x010 = 8 */
    OP3F_ULONG                    SensorSubType;                            /* +0x014 = 2 */
    OP3F_ULONG                    Capabilities;                             /* +0x018 = 0x101 */
    OP3F_WCHAR                    ManufacturerName[OP3F_WINBIO_MAX_STRING_LEN]; /* +0x01C */
    OP3F_WCHAR                    ModelName[OP3F_WINBIO_MAX_STRING_LEN];        /* +0x21C */
    OP3F_WCHAR                    SerialNumber[OP3F_WINBIO_MAX_STRING_LEN];     /* +0x41C */
    OP3F_WINBIO_VERSION           FirmwareVersion;                          /* +0x61C */
    OP3F_ULONG                    SupportedFormatEntries;                   /* +0x624 = 1 */
    OP3F_WINBIO_REGISTERED_FORMAT SupportedFormat[1];                       /* +0x628 */
} OP3F_WINBIO_SENSOR_ATTRIBUTES;

/* Exact 0x08 bytes — verified in fpc_wbdi!0x10004ca0 */
typedef struct {
    OP3F_ULONG   PayloadSize;    /* +0x00 = 0x08 */
    OP3F_HRESULT WinBioHresult;  /* +0x04 */
} OP3F_WINBIO_BLANK_PAYLOAD;

/* Exact 0x10 bytes — verified in fpc_wbdi!0x10004da4 */
typedef struct {
    OP3F_ULONG       PayloadSize;     /* +0x00 = 0x10 */
    OP3F_HRESULT     WinBioHresult;   /* +0x04 */
    OP3F_WINBIO_DATA CalibrationData; /* +0x08 */
} OP3F_WINBIO_CALIBRATION_INFO;

/* Exact 0x14 bytes — verified in fpc_wbdi!0x10004e86 */
typedef struct {
    OP3F_ULONG       PayloadSize;       /* +0x00 = 0x14 */
    OP3F_HRESULT     WinBioHresult;     /* +0x04 */
    OP3F_ULONG       SensorStatus;      /* +0x08 (WINBIO_SENSOR_READY = 3) */
    OP3F_WINBIO_DATA VendorDiagnostics; /* +0x0C */
} OP3F_WINBIO_DIAGNOSTICS;

/* Exact 0x0C bytes */
typedef struct {
    OP3F_ULONG   PayloadSize;     /* +0x00 = 0x0C */
    OP3F_HRESULT WinBioHresult;   /* +0x04 */
    OP3F_ULONG   IndicatorStatus; /* +0x08 */
} OP3F_WINBIO_SET_INDICATOR;

/* Exact 0x10 bytes */
typedef struct {
    OP3F_ULONG   PayloadSize;        /* +0x00 = 0x10 */
    OP3F_HRESULT WinBioHresult;      /* +0x04 */
    OP3F_ULONG   NumberOfAlgorithms; /* +0x08 */
    OP3F_ULONG   AlgorithmId[1];     /* +0x0C */
} OP3F_WINBIO_SUPPORTED_ALGORITHMS;

/* Exact 0x20 bytes input — verified in fpc_wbdi!0x10002758 & FpcSensorAdapter!0x10002380 */
typedef struct {
    OP3F_ULONG                    PayloadSize;   /* +0x00 */
    OP3F_UCHAR                    Purpose;       /* +0x04 */
    OP3F_UCHAR                    Pad0;          /* +0x05 */
    OP3F_WINBIO_REGISTERED_FORMAT Format;        /* +0x06 */
    OP3F_UCHAR                    VendorFormat[16]; /* +0x0A..+0x19 */
    OP3F_UCHAR                    Pad1[2];       /* +0x1A..+0x1B */
    OP3F_ULONG                    Flags;         /* +0x1C */
} OP3F_WINBIO_CAPTURE_PARAMETERS;

/* Exact 0x20 bytes WINBIO_BIR — verified in fpc_wbdi!0x10004122 & FpcEngineAdapter!0x100044e8 */
typedef struct {
    OP3F_WINBIO_DATA HeaderBlock;        /* +0x00 = {0, 0} */
    OP3F_WINBIO_DATA StandardDataBlock;  /* +0x08 = {0, 0} */
    OP3F_WINBIO_DATA VendorDataBlock;    /* +0x10 = {Size=0x0C, Offset=0x20} */
    OP3F_WINBIO_DATA SignatureBlock;     /* +0x18 = {0, 0} */
} OP3F_WINBIO_BIR;

/* Exact 0x44 bytes output — verified byte-for-byte in fpc_wbdi!0x10004122,
 * FpcSensorAdapter!PushDataToEngine (0x10002afa: SampleBuf=buf+0x14, SampleSize=*(u32*)(buf+0x10)),
 * and FpcEngineAdapter!AcceptSampleData (0x100044e8: requires SampleSize >= 0x20)! */
typedef struct {
    OP3F_ULONG      PayloadSize;         /* +0x00 = 0x44 */
    OP3F_HRESULT    WinBioHresult;       /* +0x04 = S_OK (0) or WINBIO_E_* */
    OP3F_ULONG      SensorStatus;        /* +0x08 = 1 (ACCEPT), 2 (REJECT), 4 (BUSY), 6 (FAILURE) */
    OP3F_ULONG      RejectDetail;        /* +0x0C = 0 or WINBIO_FP_POOR_QUALITY (7) */
    OP3F_ULONG      CaptureDataSize;     /* +0x10 = 0x2C (0x20 BIR + 0x0C VendorData) */
    OP3F_WINBIO_BIR Bir;                 /* +0x14..+0x33 (inline SampleBuffer starts here!) */
    OP3F_ULONG      VendorData[3];       /* +0x34..+0x3F ({0,0,0} at Bir+0x20) */
    OP3F_ULONG      TrailingPad;         /* +0x40..+0x43 (0; matches stock fpc_wbdi 0x44 size) */
} OP3F_WINBIO_CAPTURE_DATA;

_Static_assert(sizeof(OP3F_WINBIO_SENSOR_ATTRIBUTES) == 0x62CU, "WINBIO_SENSOR_ATTRIBUTES must be 0x62C bytes");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_SENSOR_ATTRIBUTES, SensorType) == 0x10U, "SensorType at +0x10");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_SENSOR_ATTRIBUTES, ManufacturerName) == 0x1CU, "ManufacturerName at +0x1C");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_SENSOR_ATTRIBUTES, ModelName) == 0x21CU, "ModelName at +0x21C");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_SENSOR_ATTRIBUTES, SerialNumber) == 0x41CU, "SerialNumber at +0x41C");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_SENSOR_ATTRIBUTES, FirmwareVersion) == 0x61CU, "FirmwareVersion at +0x61C");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_SENSOR_ATTRIBUTES, SupportedFormat) == 0x628U, "SupportedFormat at +0x628");
_Static_assert(sizeof(OP3F_WINBIO_BLANK_PAYLOAD) == 0x08U, "WINBIO_BLANK_PAYLOAD must be 0x08 bytes");
_Static_assert(sizeof(OP3F_WINBIO_CALIBRATION_INFO) == 0x10U, "WINBIO_CALIBRATION_INFO must be 0x10 bytes");
_Static_assert(sizeof(OP3F_WINBIO_DIAGNOSTICS) == 0x14U, "WINBIO_DIAGNOSTICS must be 0x14 bytes");
_Static_assert(sizeof(OP3F_WINBIO_SET_INDICATOR) == 0x0CU, "WINBIO_SET_INDICATOR must be 0x0C bytes");
_Static_assert(sizeof(OP3F_WINBIO_SUPPORTED_ALGORITHMS) == 0x10U, "WINBIO_SUPPORTED_ALGORITHMS must be 0x10 bytes");
_Static_assert(sizeof(OP3F_WINBIO_CAPTURE_PARAMETERS) == 0x20U, "WINBIO_CAPTURE_PARAMETERS must be 0x20 bytes");
_Static_assert(sizeof(OP3F_WINBIO_BIR) == 0x20U, "WINBIO_BIR must be 0x20 bytes");
_Static_assert(sizeof(OP3F_WINBIO_CAPTURE_DATA) == 0x44U, "WINBIO_CAPTURE_DATA must be 0x44 bytes");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_CAPTURE_DATA, CaptureDataSize) == 0x10U, "CaptureDataSize at +0x10");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_CAPTURE_DATA, Bir) == 0x14U, "Bir at +0x14");
_Static_assert(__builtin_offsetof(OP3F_WINBIO_CAPTURE_DATA, VendorData) == 0x34U, "VendorData at +0x34");

/* ---- QcTrEE8996.sys & OP3 fpctzapp.mbn Verified Protocol Constants ---- */
#define OP3F_IOCTL_TR_EXECUTE_FUNCTION      0x00568004U
#define OP3F_TA_BUF_WORDS                   16U         /* 64 B req + 64 B resp */
#define OP3F_TA_BUF_BYTES                   64U
#define OP3F_TA_RESP_SENTINEL               9U          /* lib_fpc_tac_shared.so sentinel */

#define OP3F_TA_CMD_INIT_SENSOR_CFG         0x00U       /* bl 0x8b1c */
#define OP3F_TA_CMD_NOOP_OK                 0x01U       /* returns 0 */
#define OP3F_TA_CMD_BEGIN_ENROL             0x03U       /* fpc_ta_begin_enrol (0x4440) */
#define OP3F_TA_CMD_ENROL                   0x04U       /* fpc_ta_enrol (0x44ec) */
#define OP3F_TA_CMD_END_ENROL               0x05U       /* fpc_ta_end_enrol (0x4604) */
#define OP3F_TA_CMD_GET_EXT_ENROL_DATA      0x06U       /* fpc_ta_get_extended_enrol_data (0x4754) */
#define OP3F_TA_CMD_BEGIN_IDENTIFY          0x07U       /* fpc_ta_begin_identify (0x48d0) */
#define OP3F_TA_CMD_IDENTIFY                0x08U       /* fpc_ta_identify (0x4d64) */
#define OP3F_TA_CMD_END_IDENTIFY            0x09U       /* fpc_ta_end_identify (0x529c) */
#define OP3F_TA_CMD_CHECK_FINGER_PRESENT    0x0AU       /* fpc_ta_check_finger_present (0x546c -> 0x8514) */
#define OP3F_TA_CMD_CHECK_FINGER_LOST       0x0BU       /* fpc_ta_check_finger_lost (0x54a8 -> 0x8684) */
#define OP3F_TA_CMD_FINGER_DETECT_INIT      0x0CU       /* fpc_ta_wakeup_setup (0x5ad0) */
#define OP3F_TA_CMD_FINGER_DETECT_START     0x0DU       /* fpc_lib_12zones_wakeup_setup (0x8a14) */
#define OP3F_TA_CMD_WAKEUP_QUAL             0x0EU       /* fpc_ta_wakeup_qualification (0x5b08) */
#define OP3F_TA_CMD_LOAD_EMPTY_DB           0x11U       /* fpc_ta_load_empty_db (0x5670) */
#define OP3F_TA_CMD_SET_TEMPLATE_DB         0x12U       /* fpc_ta_load_db_from_blob (0x56c8, shbuf) */
#define OP3F_TA_CMD_GET_DB_BLOB_SIZE        0x13U       /* fpc_ta_get_db_blob_size (0x5758) */
#define OP3F_TA_CMD_GET_DB_BLOB             0x14U       /* fpc_ta_get_db_blob (0x57b0, shbuf) */
#define OP3F_TA_CMD_GET_INDICES             0x15U       /* fpc_ta_get_indices (0x47ec) */
#define OP3F_TA_CMD_GET_TEMPLATE_COUNT      0x16U       /* fpc_ta_get_template_count (0x4c68) */
#define OP3F_TA_CMD_DELETE_TEMPLATE         0x17U       /* fpc_ta_delete_template (0x54e4) */
#define OP3F_TA_CMD_INIT_FINGER_DETECT      0x19U       /* fpc_ta_init_finger_detect (0x53f4 -> 0x8514) */
#define OP3F_TA_CMD_START_FINGER_DETECT     0x1AU       /* fpc_ta_start_finger_detect (0x5430 -> 0x8514) */
#define OP3F_TA_CMD_CAPTURE_IMAGE           0x1BU       /* fpc_ta_capture_image (0x5890 -> 0x8710) */
#define OP3F_TA_CMD_GET_TEMPLATE_STORAGE    0x1DU       /* fpc_ta_get_template_storage_type (0x586c) */
#define OP3F_TA_CMD_SET_ACTIVE_FP_SET       0x1EU       /* fpc_ta_set_active_fingerprint_set (0x4380) */
#define OP3F_TA_CMD_SELFTEST                0x20U       /* fpc_ta_selftest (0x5a1c) */
#define OP3F_TA_CMD_CHECKERBOARDTEST        0x21U       /* fpc_ta_checkerboardtest */
#define OP3F_TA_CMD_GET_TPL_ID_BY_INDEX     0x23U       /* fpc_ta_get_template_id_from_index (0x4cc0) */
#define OP3F_TA_CMD_GET_TEMPLATE_DB_ID      0x24U       /* fpc_ta_get_template_db_id (0x5b40) */
#define OP3F_TA_CMD_VALIDATE_AUTH_CHALLENGE 0x26U       /* fpc_ta_validate_auth_challenge (0x5be8, shbuf 0x45B) */
#define OP3F_TA_CMD_GET_HW_AUTH_CHALLENGE   0x27U       /* fpc_ta_get_hw_auth_challenge (0x5dd0) */
#define OP3F_TA_CMD_GET_SENSOR_INFO         0x2EU       /* resp[4]=56, resp[5]=192, resp+8=rc */
#define OP3F_TA_CMD_IS_ENGINEERING          0x2FU
#define OP3F_TA_CMD_GET_REMAINING_TOUCHES   0x30U       /* resp[1]=rem_touches, resp[2]=rc */
#define OP3F_TA_CMD_MAX                     0x30U
#define OP3F_TA_ENROL_DATA_BYTES            0x24U       /* sizeof(fpc_enroll_data_t), verified 0x4546 (cmp sl,#0x23; bhi) */

#define OP3F_EXPECTED_SENSOR_WIDTH          56U         /* 0x38 — op3_fpctzapp.mbn!0x8a8c */
#define OP3F_EXPECTED_SENSOR_HEIGHT         192U        /* 0xC0 — op3_fpctzapp.mbn!0x8a90 */

/* ---- Retail HP FpcEngineAdapter.dll IOCTL 0x00442014 Target & Command IDs ---- */
#define OP3F_HP_TARGET_BIO                  1U
#define OP3F_HP_TARGET_SECURE_DB            4U
#define OP3F_HP_TARGET_DEBUG_IMG            6U
#define OP3F_HP_TARGET_LIFECYCLE            9U
#define OP3F_HP_TARGET_TEMPLATE_CRYPTO      10U

#define OP3F_HP_CMD_BIO_BEGIN_ENROL         0x00U
#define OP3F_HP_CMD_BIO_ENROL               0x01U
#define OP3F_HP_CMD_BIO_END_ENROL           0x02U
#define OP3F_HP_CMD_BIO_IDENTIFY            0x03U
#define OP3F_HP_CMD_BIO_CHECK_UPDATED       0x04U
#define OP3F_HP_CMD_BIO_CLEAR_TEMPLATES     0x0AU

#define OP3F_HP_CMD_DB_GET_SIZE             0x09U
#define OP3F_HP_CMD_DB_WRITE_CHUNK          0x0BU
#define OP3F_HP_CMD_DB_READ_CHUNK           0x0CU

#define OP3F_HP_CMD_LIFE_DEINIT             0x01U
#define OP3F_HP_CMD_LIFE_INIT               0x02U
#define OP3F_HP_CMD_LIFE_TELEMETRY          0x03U

#define OP3F_HP_CMD_TPL_CREATE_KEY          0x00U
#define OP3F_HP_CMD_TPL_IDENTIFY_HMAC       0x01U
#define OP3F_HP_CMD_TPL_BIND_OWNER          0x02U
#define OP3F_HP_CMD_TPL_LOAD                0x03U
#define OP3F_HP_CMD_TPL_EXPORT              0x04U

#define OP3F_HP_MAX_CHUNK_BYTES             0xFFF8U     /* verified FpcEngineAdapter!0x10003154/3338/5888 */
#define OP3F_MAX_SLOTS                      5U          /* OP3 fpctzapp.mbn fpc_db max slots = 5 (0x6b08) */
#define OP3F_MAX_DB_BYTES                   (256U * 1024U)
#define OP3F_MAX_HELLO_KEYS                 4U
#define OP3F_HELLO_KEY_MAX_LEN              64U
#define OP3F_HW_AUTH_TOKEN_LEN              0x45U       /* 69 B Android hw_auth_token_t (0x5c14) */
#define OP3F_DB_META_MAGIC                  0x33504F44U /* "DOP3" */
#define OP3F_DB_META_VERSION                2U
#define OP3F_ENROL_QUIET_BAD_LIMIT          3U          /* Absorb 2 consecutive bad sub-touches; emit on 3rd+ */

/* Wrapped OP3 DB metadata header persisted in both secure.db and WinBioStorageAdapter */
typedef struct {
    OP3F_ULONG Magic;                       /* +0x00 = OP3F_DB_META_MAGIC */
    OP3F_ULONG Version;                     /* +0x04 = OP3F_DB_META_VERSION */
    OP3F_ULONG Generation;                  /* +0x08 monotonic generation counter */
    OP3F_ULONG RawDbSize;                   /* +0x0C size of raw OP3 fpctzapp DB blob following */
    OP3F_ULONG NextTid;                     /* +0x10 next monotonic non-zero HP template ID */
    OP3F_ULONG SlotCount;                   /* +0x14 number of populated slots (0..5) */
    OP3F_ULONG SlotTid[OP3F_MAX_SLOTS];     /* +0x18..+0x2B hp_tid per OP3 slot 0..4 (0=empty) */
    OP3F_ULONG ExportedTid;                 /* +0x2C specific tid exported by (10,0x04), or 0 for full DB */
} OP3F_DB_META_HEADER;

_Static_assert(sizeof(OP3F_DB_META_HEADER) == 0x30U, "OP3F_DB_META_HEADER must be 0x30 bytes");

/* Exact QcTrEE8996 IOCTL_TR_EXECUTE_FUNCTION (0x00568004) structs (op3touch.c L238-250) */
typedef struct {
    OP3F_ULONG     Reserved[3];     /* +0x00..+0x0B = 0 */
    OP3F_ULONG     FunctionCode;    /* +0x0C = 0 (SecureAppServiceSend) */
    OP3F_LONGLONG  InputBufferPtr;  /* +0x10 */
    OP3F_ULONGLONG InputBufferLen;  /* +0x18 */
    OP3F_LONGLONG  OutputBufferPtr; /* +0x20 */
    OP3F_ULONGLONG OutputBufferLen; /* +0x28 */
} OP3F_TR_EXECUTE_IN;

typedef struct {
    OP3F_ULONG BytesWritten;
    OP3F_ULONG Reserved[3];
} OP3F_TR_EXECUTE_OUT;

_Static_assert(sizeof(OP3F_TR_EXECUTE_IN) == 0x30U, "TR_EXECUTE_IN must be 0x30 bytes");
_Static_assert(sizeof(OP3F_TR_EXECUTE_OUT) == 0x10U, "TR_EXECUTE_OUT must be 0x10 bytes");

/* Live Stage-1/2 Probe State (exposed via IOCTL_OP3FPC_GET_PROBE_INFO = 0x00442040) */
typedef struct {
    OP3F_ULONG    StructSize;         /* sizeof(OP3F_PROBE_STATE) */
    OP3F_ULONG    Stage;              /* 1..5 */
    OP3F_UCHAR    ProbeDone;          /* 1 once probe thread completed */
    OP3F_UCHAR    SensorReady;        /* 1 if TaInitRc==0 && TaInfoRc==0 */
    OP3F_UCHAR    PoweredByDriver;    /* 0 if bootshim already powered GPIO14 */
    OP3F_UCHAR    StrapIds;           /* bit0=GPIO25(ID0), bit1=GPIO143(ID1) */
    OP3F_UCHAR    SensorWidth;        /* 56 on OP3 FPC1020/1245 */
    OP3F_UCHAR    SensorHeight;       /* 192 on OP3 FPC1020/1245 */
    OP3F_UCHAR    TreeIoctlMode;      /* 0=IRP_MJ_DEVICE_CONTROL, 1=INTERNAL */
    OP3F_UCHAR    ProtocolStage;      /* 2 = Stage-2 0x00442014 + async capture enabled */
    OP3F_NTSTATUS TreeOpenRc;
    OP3F_ULONG    TaInitRc;
    OP3F_ULONG    TaInfoRc;
    OP3F_ULONG    TaModeRc;
    OP3F_ULONG    StorageType;
    OP3F_ULONG    TaCountRc;
    OP3F_ULONG    TemplateCount;
    OP3F_ULONG    SelfTestRc;
    OP3F_ULONG    SelfTestResult;
    OP3F_ULONG    WakeRearmRc;
    OP3F_NTSTATUS WbdiIfRc;
    OP3F_ULONG    IoctlGetAttrCount;
    OP3F_ULONG    IoctlGetStatusCount;
    OP3F_ULONG    IoctlResetCount;
    OP3F_ULONG    IoctlOtherCount;
} OP3F_PROBE_STATE;

/* Vendor TA Proxy Request/Response (IOCTL_OP3FPC_SEND_TA_CMD = 0x00442044) */
#define OP3F_PROXY_FLAG_REARM_WAKE  0x00000001U

typedef struct {
    OP3F_ULONG CmdId;
    OP3F_ULONG Flags;
    OP3F_ULONG ReqWords[OP3F_TA_BUF_WORDS];
} OP3F_TA_PROXY_IN;

typedef struct {
    OP3F_NTSTATUS TreeStatus;
    OP3F_ULONG    TaStatus;
    OP3F_ULONG    ReqWordsOut[OP3F_TA_BUF_WORDS];
    OP3F_ULONG    RespWordsOut[OP3F_TA_BUF_WORDS];
} OP3F_TA_PROXY_OUT;

_Static_assert(sizeof(OP3F_TA_PROXY_IN) == 0x48U, "OP3F_TA_PROXY_IN must be 0x48 bytes");
_Static_assert(sizeof(OP3F_TA_PROXY_OUT) == 0x88U, "OP3F_TA_PROXY_OUT must be 0x88 bytes");

/* ---- Pure, Freestanding Memory Helpers (zero libc dependencies, 100% host-testable) ---- */
static inline void op3f_mem_zero(volatile void *dst, OP3F_ULONG n) {
    volatile OP3F_UCHAR *d = (volatile OP3F_UCHAR *)dst;
    for (OP3F_ULONG i = 0U; i < n; ++i) d[i] = 0U;
}

static inline void op3f_mem_copy(volatile void *dst, const volatile void *src, OP3F_ULONG n) {
    volatile OP3F_UCHAR *d = (volatile OP3F_UCHAR *)dst;
    const volatile OP3F_UCHAR *s = (const volatile OP3F_UCHAR *)src;
    for (OP3F_ULONG i = 0U; i < n; ++i) d[i] = s[i];
}

static inline OP3F_BOOLEAN op3f_mem_eq(const void *a, const void *b, OP3F_ULONG n) {
    const OP3F_UCHAR *pa = (const OP3F_UCHAR *)a;
    const OP3F_UCHAR *pb = (const OP3F_UCHAR *)b;
    OP3F_UCHAR diff = 0U;
    for (OP3F_ULONG i = 0U; i < n; ++i) {
        diff |= (OP3F_UCHAR)(pa[i] ^ pb[i]);
    }
    return (diff == 0U) ? 1U : 0U;
}

static inline OP3F_ULONG op3f_rd_le32(const void *p, OP3F_ULONG off) {
    const OP3F_UCHAR *b = (const OP3F_UCHAR *)p + off;
    return ((OP3F_ULONG)b[0]) |
           ((OP3F_ULONG)b[1] << 8) |
           ((OP3F_ULONG)b[2] << 16) |
           ((OP3F_ULONG)b[3] << 24);
}

static inline void op3f_wr_le32(void *p, OP3F_ULONG off, OP3F_ULONG v) {
    OP3F_UCHAR *b = (OP3F_UCHAR *)p + off;
    b[0] = (OP3F_UCHAR)(v & 0xFFU);
    b[1] = (OP3F_UCHAR)((v >> 8) & 0xFFU);
    b[2] = (OP3F_UCHAR)((v >> 16) & 0xFFU);
    b[3] = (OP3F_UCHAR)((v >> 24) & 0xFFU);
}

static inline void op3f_wr_be32(void *p, OP3F_ULONG off, OP3F_ULONG v) {
    OP3F_UCHAR *b = (OP3F_UCHAR *)p + off;
    b[0] = (OP3F_UCHAR)((v >> 24) & 0xFFU);
    b[1] = (OP3F_UCHAR)((v >> 16) & 0xFFU);
    b[2] = (OP3F_UCHAR)((v >> 8) & 0xFFU);
    b[3] = (OP3F_UCHAR)(v & 0xFFU);
}

static inline void op3f_wr_le16(void *p, OP3F_ULONG off, OP3F_USHORT v) {
    OP3F_UCHAR *b = (OP3F_UCHAR *)p + off;
    b[0] = (OP3F_UCHAR)(v & 0xFFU);
    b[1] = (OP3F_UCHAR)((v >> 8) & 0xFFU);
}

static inline void op3f_copy_wstr_fixed(OP3F_WCHAR *dst, OP3F_ULONG max_chars, const OP3F_WCHAR *src) {
    if (!dst || max_chars == 0U) return;
    OP3F_ULONG i = 0U;
    if (src) {
        while (i + 1U < max_chars && src[i] != 0U) {
            dst[i] = src[i];
            i++;
        }
    }
    while (i < max_chars) {
        dst[i] = 0U;
        i++;
    }
}

static inline OP3F_UCHAR op3f_decode_straps(OP3F_ULONG gpio25_in_out, OP3F_ULONG gpio143_in_out) {
    return (OP3F_UCHAR)((gpio25_in_out & 1U) | ((gpio143_in_out & 1U) << 1));
}

/* ---- Pure-C Freestanding SHA-256 & HMAC-SHA256 (RFC 6234 / FIPS 180-4) ---- */
typedef struct {
    OP3F_ULONG h[8];
    OP3F_ULONG bit_lo;
    OP3F_ULONG bit_hi;
    OP3F_ULONG buf_len;
    OP3F_UCHAR buf[64];
} OP3F_SHA256_CTX;

static inline OP3F_ULONG op3f_rotr32(OP3F_ULONG x, OP3F_ULONG n) {
    return (x >> n) | (x << (32U - n));
}

static inline void op3f_sha256_transform(OP3F_SHA256_CTX *ctx, const OP3F_UCHAR block[64]) {
    static const OP3F_ULONG k[64] = {
        0x428A2F98U, 0x71374491U, 0xB5C0FBCFU, 0xE9B5DBA5U, 0x3956C25BU, 0x59F111F1U, 0x923F82A4U, 0xAB1C5ED5U,
        0xD807AA98U, 0x12835B01U, 0x243185BEU, 0x550C7DC3U, 0x72BE5D74U, 0x80DEB1FEU, 0x9BDC06A7U, 0xC19BF174U,
        0xE49B69C1U, 0xEFBE4786U, 0x0FC19DC6U, 0x240CA1CCU, 0x2DE92C6FU, 0x4A7484AAU, 0x5CB0A9DCU, 0x76F988DAU,
        0x983E5152U, 0xA831C66DU, 0xB00327C8U, 0xBF597FC7U, 0xC6E00BF3U, 0xD5A79147U, 0x06CA6351U, 0x14292967U,
        0x27B70A85U, 0x2E1B2138U, 0x4D2C6DFCU, 0x53380D13U, 0x650A7354U, 0x766A0ABBU, 0x81C2C92EU, 0x92722C85U,
        0xA2BFE8A1U, 0xA81A664BU, 0xC24B8B70U, 0xC76C51A3U, 0xD192E819U, 0xD6990624U, 0xF40E3585U, 0x106AA070U,
        0x19A4C116U, 0x1E376C08U, 0x2748774CU, 0x34B0BCB5U, 0x391C0CB3U, 0x4ED8AA4AU, 0x5B9CCA4FU, 0x682E6FF3U,
        0x748F82EEU, 0x78A5636FU, 0x84C87814U, 0x8CC70208U, 0x90BEFFFAU, 0xA4506CEBU, 0xBEF9A3F7U, 0xC67178F2U
    };
    OP3F_ULONG w[64];
    for (OP3F_ULONG i = 0U; i < 16U; ++i) {
        OP3F_ULONG j = i * 4U;
        w[i] = ((OP3F_ULONG)block[j] << 24) |
               ((OP3F_ULONG)block[j + 1U] << 16) |
               ((OP3F_ULONG)block[j + 2U] << 8) |
               ((OP3F_ULONG)block[j + 3U]);
    }
    for (OP3F_ULONG i = 16U; i < 64U; ++i) {
        OP3F_ULONG s0 = op3f_rotr32(w[i - 15U], 7U) ^ op3f_rotr32(w[i - 15U], 18U) ^ (w[i - 15U] >> 3);
        OP3F_ULONG s1 = op3f_rotr32(w[i - 2U], 17U) ^ op3f_rotr32(w[i - 2U], 19U) ^ (w[i - 2U] >> 10);
        w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
    }

    OP3F_ULONG a = ctx->h[0], b = ctx->h[1], c = ctx->h[2], d = ctx->h[3];
    OP3F_ULONG e = ctx->h[4], f = ctx->h[5], g = ctx->h[6], h = ctx->h[7];
    for (OP3F_ULONG i = 0U; i < 64U; ++i) {
        OP3F_ULONG S1 = op3f_rotr32(e, 6U) ^ op3f_rotr32(e, 11U) ^ op3f_rotr32(e, 25U);
        OP3F_ULONG ch = (e & f) ^ ((~e) & g);
        OP3F_ULONG temp1 = h + S1 + ch + k[i] + w[i];
        OP3F_ULONG S0 = op3f_rotr32(a, 2U) ^ op3f_rotr32(a, 13U) ^ op3f_rotr32(a, 22U);
        OP3F_ULONG maj = (a & b) ^ (a & c) ^ (b & c);
        OP3F_ULONG temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    ctx->h[0] += a; ctx->h[1] += b; ctx->h[2] += c; ctx->h[3] += d;
    ctx->h[4] += e; ctx->h[5] += f; ctx->h[6] += g; ctx->h[7] += h;
}

static inline void op3f_sha256_init(OP3F_SHA256_CTX *ctx) {
    ctx->h[0] = 0x6A09E667U; ctx->h[1] = 0xBB67AE85U;
    ctx->h[2] = 0x3C6EF372U; ctx->h[3] = 0xA54FF53AU;
    ctx->h[4] = 0x510E527FU; ctx->h[5] = 0x9B05688CU;
    ctx->h[6] = 0x1F83D9ABU; ctx->h[7] = 0x5BE0CD19U;
    ctx->bit_lo = 0U;
    ctx->bit_hi = 0U;
    ctx->buf_len = 0U;
}

static inline void op3f_sha256_update(OP3F_SHA256_CTX *ctx, const OP3F_UCHAR *data, OP3F_ULONG len) {
    if (!data || len == 0U) return;
    OP3F_ULONG add_lo = len << 3;
    OP3F_ULONG add_hi = len >> 29;
    OP3F_ULONG new_lo = ctx->bit_lo + add_lo;
    if (new_lo < ctx->bit_lo) add_hi += 1U;
    ctx->bit_lo = new_lo;
    ctx->bit_hi += add_hi;

    OP3F_ULONG off = 0U;
    while (off < len) {
        OP3F_ULONG space = 64U - ctx->buf_len;
        OP3F_ULONG take = (len - off < space) ? (len - off) : space;
        op3f_mem_copy(ctx->buf + ctx->buf_len, data + off, take);
        ctx->buf_len += take;
        off += take;
        if (ctx->buf_len == 64U) {
            op3f_sha256_transform(ctx, ctx->buf);
            ctx->buf_len = 0U;
        }
    }
}

static inline void op3f_sha256_final(OP3F_SHA256_CTX *ctx, OP3F_UCHAR digest[32]) {
    ctx->buf[ctx->buf_len++] = 0x80U;
    if (ctx->buf_len > 56U) {
        op3f_mem_zero(ctx->buf + ctx->buf_len, 64U - ctx->buf_len);
        op3f_sha256_transform(ctx, ctx->buf);
        ctx->buf_len = 0U;
    }
    op3f_mem_zero(ctx->buf + ctx->buf_len, 56U - ctx->buf_len);
    op3f_wr_be32(ctx->buf, 56U, ctx->bit_hi);
    op3f_wr_be32(ctx->buf, 60U, ctx->bit_lo);
    op3f_sha256_transform(ctx, ctx->buf);
    for (OP3F_ULONG i = 0U; i < 8U; ++i) {
        op3f_wr_be32(digest, i * 4U, ctx->h[i]);
    }
}

static inline void op3f_sha256(const OP3F_UCHAR *data, OP3F_ULONG len, OP3F_UCHAR digest[32]) {
    OP3F_SHA256_CTX ctx;
    op3f_sha256_init(&ctx);
    op3f_sha256_update(&ctx, data, len);
    op3f_sha256_final(&ctx, digest);
}

static inline void op3f_hmac_sha256(
    const OP3F_UCHAR *key, OP3F_ULONG key_len,
    const OP3F_UCHAR *msg, OP3F_ULONG msg_len,
    OP3F_UCHAR out_mac[32])
{
    OP3F_UCHAR kblock[64];
    OP3F_UCHAR ipad[64];
    OP3F_UCHAR opad[64];
    OP3F_UCHAR inner[32];
    OP3F_SHA256_CTX ctx;

    op3f_mem_zero(kblock, 64U);
    if (key && key_len > 64U) {
        op3f_sha256(key, key_len, kblock);
    } else if (key && key_len > 0U) {
        op3f_mem_copy(kblock, key, key_len);
    }
    for (OP3F_ULONG i = 0U; i < 64U; ++i) {
        ipad[i] = (OP3F_UCHAR)(kblock[i] ^ 0x36U);
        opad[i] = (OP3F_UCHAR)(kblock[i] ^ 0x5CU);
    }
    op3f_sha256_init(&ctx);
    op3f_sha256_update(&ctx, ipad, 64U);
    op3f_sha256_update(&ctx, msg, msg_len);
    op3f_sha256_final(&ctx, inner);

    op3f_sha256_init(&ctx);
    op3f_sha256_update(&ctx, opad, 64U);
    op3f_sha256_update(&ctx, inner, 32U);
    op3f_sha256_final(&ctx, out_mac);

    op3f_mem_zero(kblock, 64U);
    op3f_mem_zero(ipad, 64U);
    op3f_mem_zero(opad, 64U);
    op3f_mem_zero(inner, 32U);
}

/*
 * Construct the exact 69-byte (0x45 B) Android hw_auth_token_t accepted by
 * op3_fpctzapp.mbn!fpc_ta_validate_auth_challenge (0x5be8..0x5d68) when
 * SET_ENCAPSULATED_KEY has not been invoked (key_len==0 -> tz.img 0xb0ae220
 * zero-pads the 64-byte HMAC-SHA256 key block to 0x00*64 and returns 0!).
 */
static inline void op3f_build_hw_auth_token(
    OP3F_ULONG challenge_lo,
    OP3F_ULONG challenge_hi,
    OP3F_ULONG user_id_lo,
    OP3F_ULONG user_id_hi,
    OP3F_UCHAR out_token[OP3F_HW_AUTH_TOKEN_LEN])
{
    op3f_mem_zero(out_token, OP3F_HW_AUTH_TOKEN_LEN);
    out_token[0] = 0U; /* HW_AUTH_TOKEN_VERSION = 0 */
    op3f_wr_le32(out_token, 0x01U, challenge_lo);
    op3f_wr_le32(out_token, 0x05U, challenge_hi);
    op3f_wr_le32(out_token, 0x09U, user_id_lo);
    op3f_wr_le32(out_token, 0x0DU, user_id_hi);
    /* Bytes 0x11..0x24 remain 0; HMAC-SHA256(key="", token[0..0x24]) at 0x25..0x44 */
    op3f_hmac_sha256(0, 0U, out_token, 0x25U, out_token + 0x25U);
}

/*
 * Compute Windows 10 RS1 WBF v4.0 PCP_HMAC_AUTH_SIGNATURE authorization digest
 * (verified in wbiosrvc.dll 0x1004a68c & 0x10068390: policyRef = SHA256(SID),
 * expiration = -30 = 0xFFFFFFE2):
 *   aHash = SHA256(nonce || be32(-30) || SHA256(sid))
 *   auth  = HMAC-SHA256(key, aHash)
 */
static inline void op3f_compute_winbio_auth_hmac(
    const OP3F_UCHAR *key, OP3F_ULONG key_len,
    const OP3F_UCHAR *sid, OP3F_ULONG sid_len,
    const OP3F_UCHAR *nonce, OP3F_ULONG nonce_len,
    OP3F_UCHAR out_hmac[32])
{
    OP3F_UCHAR policy_ref[32];
    OP3F_UCHAR exp_be[4];
    OP3F_UCHAR ahash[32];
    OP3F_SHA256_CTX ctx;

    op3f_sha256(sid, sid_len, policy_ref);
    op3f_wr_be32(exp_be, 0U, 0xFFFFFFE2U); /* -30 seconds (wbiosrvc!0x100683d2) */

    op3f_sha256_init(&ctx);
    op3f_sha256_update(&ctx, nonce, nonce_len);
    op3f_sha256_update(&ctx, exp_be, 4U);
    op3f_sha256_update(&ctx, policy_ref, 32U);
    op3f_sha256_final(&ctx, ahash);

    op3f_hmac_sha256(key, key_len, ahash, 32U, out_hmac);
}

/* Parse op3_fpctzapp.mbn cmd 0x2E (fpc_ta_get_sensor_info @ 0x3892/0x3ac4/0x8a8c) response:
 *   resp_bytes[4] = width (0x38 = 56), resp_bytes[5] = height (0xC0 = 192), resp_u32[2] = status (0=OK). */
static inline OP3F_BOOLEAN op3f_parse_sensor_info(
    const OP3F_ULONG resp_words[OP3F_TA_BUF_WORDS],
    OP3F_UCHAR *out_width,
    OP3F_UCHAR *out_height,
    OP3F_ULONG *out_rc)
{
    if (!resp_words) return 0U;
    OP3F_ULONG w1 = resp_words[1];
    OP3F_ULONG rc = resp_words[2];
    OP3F_UCHAR width  = (OP3F_UCHAR)(w1 & 0xFFU);
    OP3F_UCHAR height = (OP3F_UCHAR)((w1 >> 8) & 0xFFU);
    if (out_width)  *out_width  = width;
    if (out_height) *out_height = height;
    if (out_rc)     *out_rc     = rc;
    return (rc == 0U && width > 0U && height > 0U) ? 1U : 0U;
}

/* Strict allowlist for IOCTL_OP3FPC_SEND_TA_CMD: blocks invalid/debug/disabled TA opcodes. */
static inline OP3F_BOOLEAN op3f_cmd_allowed_for_proxy(OP3F_ULONG cmd_id) {
    if (cmd_id > OP3F_TA_CMD_MAX) return 0U;
    if (cmd_id == 0x02U || cmd_id == 0x18U || cmd_id == 0x2AU ||
        cmd_id == 0x2CU || cmd_id == 0x2DU) {
        return 0U;
    }
    return 1U;
}

/* WBDI 2-call size negotiation helper (binary-verified in wbiosrvc!0x1002f5a4 & winbiosensoradapter!0x10002084) */
static inline OP3F_NTSTATUS op3f_wbdi_size_check(
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG needed_size,
    OP3F_ULONG *out_info,
    OP3F_BOOLEAN *out_write_full)
{
    *out_info = 0U;
    *out_write_full = 0U;
    if (!out_buf || out_len < 4U) {
        return OP3F_STATUS_BUFFER_TOO_SMALL;
    }
    if (out_len < needed_size) {
        *(OP3F_ULONG *)out_buf = needed_size;
        *out_info = 4U;
        return OP3F_STATUS_SUCCESS;
    }
    *out_write_full = 1U;
    return OP3F_STATUS_SUCCESS;
}

static inline OP3F_NTSTATUS op3f_fill_attributes(
    const OP3F_PROBE_STATE *st,
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG *out_info)
{
    OP3F_BOOLEAN full = 0U;
    OP3F_NTSTATUS rc = op3f_wbdi_size_check(
        out_buf, out_len, (OP3F_ULONG)sizeof(OP3F_WINBIO_SENSOR_ATTRIBUTES), out_info, &full);
    if (!full) return rc;

    static const OP3F_WCHAR k_mfg[] = { 'F','i','n','g','e','r','p','r','i','n','t',' ','C','a','r','d','s', 0 };
    static const OP3F_WCHAR k_mdl[] = { 'O','P','3',' ','F','P','C','1','0','2','0',' ','W','B','D','I', 0 };
    static const OP3F_WCHAR k_ser[] = { 'O','P','3','F','1','0','2','0','-','0','0','0','1', 0 };

    OP3F_WINBIO_SENSOR_ATTRIBUTES *a = (OP3F_WINBIO_SENSOR_ATTRIBUTES *)out_buf;
    op3f_mem_zero(a, (OP3F_ULONG)sizeof(*a));
    a->PayloadSize                   = (OP3F_ULONG)sizeof(*a);
    a->WinBioHresult                 = OP3F_S_OK;
    a->WinBioVersion.MajorVersion    = OP3F_WINBIO_WBDI_MAJOR_VERSION;
    a->WinBioVersion.MinorVersion    = OP3F_WINBIO_WBDI_MINOR_VERSION;
    a->SensorType                    = OP3F_WINBIO_TYPE_FINGERPRINT;
    a->SensorSubType                 = OP3F_WINBIO_FP_SENSOR_SUBTYPE_TOUCH;
    a->Capabilities                  = OP3F_WINBIO_CAPABILITY_SENSOR | OP3F_WINBIO_CAPABILITY_SECURE;
    op3f_copy_wstr_fixed(a->ManufacturerName, OP3F_WINBIO_MAX_STRING_LEN, k_mfg);
    op3f_copy_wstr_fixed(a->ModelName,        OP3F_WINBIO_MAX_STRING_LEN, k_mdl);
    op3f_copy_wstr_fixed(a->SerialNumber,     OP3F_WINBIO_MAX_STRING_LEN, k_ser);
    a->FirmwareVersion.MajorVersion  = 2U;
    a->FirmwareVersion.MinorVersion  = (st && st->SensorReady) ? (OP3F_ULONG)st->SensorWidth : 0U;
    a->SupportedFormatEntries        = 1U;
    a->SupportedFormat[0].Owner      = OP3F_WINBIO_ANSI_381_FORMAT_OWNER;
    a->SupportedFormat[0].Type       = OP3F_WINBIO_ANSI_381_FORMAT_TYPE;

    *out_info = (OP3F_ULONG)sizeof(*a);
    return OP3F_STATUS_SUCCESS;
}

static inline OP3F_NTSTATUS op3f_fill_sensor_status(
    const OP3F_PROBE_STATE *st,
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG *out_info)
{
    OP3F_BOOLEAN full = 0U;
    OP3F_NTSTATUS rc = op3f_wbdi_size_check(
        out_buf, out_len, (OP3F_ULONG)sizeof(OP3F_WINBIO_DIAGNOSTICS), out_info, &full);
    if (!full) return rc;

    OP3F_WINBIO_DIAGNOSTICS *d = (OP3F_WINBIO_DIAGNOSTICS *)out_buf;
    op3f_mem_zero(d, (OP3F_ULONG)sizeof(*d));
    d->PayloadSize   = (OP3F_ULONG)sizeof(*d);
    d->WinBioHresult = OP3F_S_OK;
    if (!st || !st->ProbeDone) {
        d->SensorStatus = OP3F_WINBIO_SENSOR_BUSY;
    } else if (st->SensorReady) {
        d->SensorStatus = OP3F_WINBIO_SENSOR_READY;
    } else {
        d->SensorStatus = OP3F_WINBIO_SENSOR_FAILURE;
    }
    *out_info = (OP3F_ULONG)sizeof(*d);
    return OP3F_STATUS_SUCCESS;
}

static inline OP3F_NTSTATUS op3f_fill_reset_payload(
    OP3F_HRESULT hr,
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG *out_info)
{
    OP3F_BOOLEAN full = 0U;
    OP3F_NTSTATUS rc = op3f_wbdi_size_check(
        out_buf, out_len, (OP3F_ULONG)sizeof(OP3F_WINBIO_BLANK_PAYLOAD), out_info, &full);
    if (!full) return rc;

    OP3F_WINBIO_BLANK_PAYLOAD *b = (OP3F_WINBIO_BLANK_PAYLOAD *)out_buf;
    b->PayloadSize   = (OP3F_ULONG)sizeof(*b);
    b->WinBioHresult = hr;
    *out_info = (OP3F_ULONG)sizeof(*b);
    return OP3F_STATUS_SUCCESS;
}

static inline OP3F_NTSTATUS op3f_fill_calibrate_payload(
    OP3F_HRESULT hr,
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG *out_info)
{
    OP3F_BOOLEAN full = 0U;
    OP3F_NTSTATUS rc = op3f_wbdi_size_check(
        out_buf, out_len, (OP3F_ULONG)sizeof(OP3F_WINBIO_CALIBRATION_INFO), out_info, &full);
    if (!full) return rc;

    OP3F_WINBIO_CALIBRATION_INFO *c = (OP3F_WINBIO_CALIBRATION_INFO *)out_buf;
    op3f_mem_zero(c, (OP3F_ULONG)sizeof(*c));
    c->PayloadSize   = (OP3F_ULONG)sizeof(*c);
    c->WinBioHresult = hr;
    *out_info = (OP3F_ULONG)sizeof(*c);
    return OP3F_STATUS_SUCCESS;
}

static inline OP3F_NTSTATUS op3f_fill_indicator_payload(
    OP3F_ULONG indicator_status,
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG *out_info)
{
    OP3F_BOOLEAN full = 0U;
    OP3F_NTSTATUS rc = op3f_wbdi_size_check(
        out_buf, out_len, (OP3F_ULONG)sizeof(OP3F_WINBIO_SET_INDICATOR), out_info, &full);
    if (!full) return rc;

    OP3F_WINBIO_SET_INDICATOR *ind = (OP3F_WINBIO_SET_INDICATOR *)out_buf;
    ind->PayloadSize     = (OP3F_ULONG)sizeof(*ind);
    ind->WinBioHresult   = OP3F_S_OK;
    ind->IndicatorStatus = indicator_status;
    *out_info = (OP3F_ULONG)sizeof(*ind);
    return OP3F_STATUS_SUCCESS;
}

static inline OP3F_NTSTATUS op3f_fill_supported_algs(
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG *out_info)
{
    OP3F_BOOLEAN full = 0U;
    OP3F_NTSTATUS rc = op3f_wbdi_size_check(
        out_buf, out_len, (OP3F_ULONG)sizeof(OP3F_WINBIO_SUPPORTED_ALGORITHMS), out_info, &full);
    if (!full) return rc;

    OP3F_WINBIO_SUPPORTED_ALGORITHMS *a = (OP3F_WINBIO_SUPPORTED_ALGORITHMS *)out_buf;
    op3f_mem_zero(a, (OP3F_ULONG)sizeof(*a));
    a->PayloadSize        = (OP3F_ULONG)sizeof(*a);
    a->WinBioHresult      = OP3F_S_OK;
    a->NumberOfAlgorithms = 0U;
    *out_info = (OP3F_ULONG)sizeof(*a);
    return OP3F_STATUS_SUCCESS;
}

static inline void op3f_fill_capture_data(
    OP3F_WINBIO_CAPTURE_DATA *cd,
    OP3F_HRESULT hr,
    OP3F_ULONG sensor_status,
    OP3F_ULONG reject_detail)
{
    op3f_mem_zero(cd, (OP3F_ULONG)sizeof(*cd));
    cd->PayloadSize                = (OP3F_ULONG)sizeof(*cd); /* 0x44 */
    cd->WinBioHresult              = hr;
    cd->SensorStatus               = sensor_status;
    cd->RejectDetail               = reject_detail;
    cd->CaptureDataSize            = (OP3F_ULONG)(sizeof(cd->Bir) + sizeof(cd->VendorData)); /* 0x2C */
    cd->Bir.VendorDataBlock.Size   = (OP3F_ULONG)sizeof(cd->VendorData); /* 0x0C */
    cd->Bir.VendorDataBlock.Offset = (OP3F_ULONG)sizeof(cd->Bir);        /* 0x20 */
}

/* ============================================================================
 * STAGE-2 PROTOCOL TRANSLATOR: HP FpcEngineAdapter (IOCTL 0x00442014) <-> OP3 TA
 * ============================================================================ */

typedef struct {
    OP3F_UCHAR Key[OP3F_HELLO_KEY_MAX_LEN];
    OP3F_UCHAR KeyId[32];
    OP3F_ULONG KeyLen;
    OP3F_UCHAR InUse;
    OP3F_UCHAR Pad[3];
} OP3F_HELLO_KEY_SLOT;

/* The newest Hello key as it is kept over a restart. Windows creates the key once and expects the sensor to remember
 * it; the OP3 TA has no place for it, so the driver stores it (registry key readable by SYSTEM only). */
#define OP3F_HELLO_STORE_MAGIC              0x4B334F48U /* "HO3K" */
#define OP3F_HELLO_STORE_VERSION            1U
typedef struct {
    OP3F_ULONG Magic;
    OP3F_ULONG Version;
    OP3F_ULONG KeyLen;
    OP3F_ULONG Reserved;
    OP3F_UCHAR Key[OP3F_HELLO_KEY_MAX_LEN];
    OP3F_UCHAR KeyId[32];                   /* SHA-256(Key), also the check that the data is intact */
} OP3F_HELLO_KEY_STORE;

_Static_assert(sizeof(OP3F_HELLO_KEY_STORE) == 0x70U, "OP3F_HELLO_KEY_STORE must be 0x70 bytes");

typedef struct {
    /* Template slot <-> HP non-zero template ID map (OP3 slots 0..4) */
    OP3F_ULONG SlotTid[OP3F_MAX_SLOTS];
    OP3F_ULONG NextTid;
    OP3F_ULONG DbGeneration;
    OP3F_ULONG AllowedSlotMask; /* bitmask of OP3 slots selected by (1,0x0A)+(10,0x03) */
    OP3F_UCHAR HasAllowedFilter;/* 1 after (1,0x0A) ClearTemplates -> enforce AllowedSlotMask */
    OP3F_UCHAR EnrollActive;
    OP3F_UCHAR LastTemplateUpdated;
    OP3F_UCHAR ActiveSetConfigured;
    OP3F_UCHAR AuthValidated;
    OP3F_UCHAR CachedEnrolValid;   /* 1 when capture_thread already executed cmd 0x04 */
    OP3F_UCHAR EnrollUiStep;       /* 0..6: WINBIO_I_MORE_DATA steps already emitted (HP max=6!) */
    OP3F_UCHAR EnrolLastProgress;  /* last TA progress 0..100 */
    OP3F_UCHAR EnrolBadStreak;     /* consecutive bad sub-touches during EnrollActive (0..2 absorbed, >=3 emitted) */
    OP3F_ULONG EnrolSubTouches;    /* total cmd 0x04 calls in current enrollment */
    OP3F_ULONG EnrolBadAbsorbed;   /* telemetry: quietly absorbed bad sub-touches during enrollment */
    OP3F_LONG  CachedEnrolHpSt;
    OP3F_ULONG CachedEnrolRem;

    /* Cached wrapped DB blob (OP3F_DB_META_HEADER + raw OP3 DB blob) for chunked export/import */
    OP3F_UCHAR *DbCache;
    OP3F_ULONG  DbCacheCap;
    OP3F_ULONG  DbCacheLen;
    OP3F_ULONG  DbReadCursor;

    /* Chunk accumulator for (4, 0x0B) secure.db load and (10, 0x03) template load */
    OP3F_UCHAR *LoadBuf;
    OP3F_ULONG  LoadCap;
    OP3F_ULONG  LoadExpected;
    OP3F_ULONG  LoadReceived;

    /* Per-template export cursor for (10, 0x04) */
    OP3F_ULONG  ExportTid;
    OP3F_ULONG  ExportCursor;

    /* Windows Hello session HMAC keys for (10, 0x00) CreateKey & (10, 0x01) IdentifySecure */
    OP3F_HELLO_KEY_SLOT HelloKeys[OP3F_MAX_HELLO_KEYS];
    OP3F_ULONG HelloKeyNewest;              /* slot of the key created last */
    OP3F_UCHAR HelloKeySave;                /* 1 = the newest key is not stored yet */
    OP3F_UCHAR HelloPad[3];

    /* Live Stage-2 telemetry counters */
    OP3F_ULONG BridgeTotal;
    OP3F_ULONG BridgeLastTargetCmd;
    OP3F_LONG  BridgeLastStatus;
    OP3F_ULONG EnrolBeginCount;
    OP3F_ULONG EnrolStepCount;
    OP3F_ULONG EnrolCompleteCount;
    OP3F_ULONG IdentifyCount;
    OP3F_ULONG IdentifyMatchCount;
    OP3F_ULONG DbSaveCount;
    OP3F_ULONG DbLoadCount;
    OP3F_ULONG AuthHandshakeOk;
    OP3F_ULONG AuthHandshakeFail;
    OP3F_ULONG LastTaCmd;
    OP3F_ULONG LastTaRc;
} OP3F_STAGE2_STATE;

/* Platform callbacks so the exact same Stage-2 translator runs in kernel & host unit tests! */
typedef struct {
    /* Execute one 64B req / 64B resp command on op3_fpctzapp.mbn (caller holds ta_mutex) */
    OP3F_NTSTATUS (*ta_exec)(
        void *ctx,
        const OP3F_ULONG req_in[OP3F_TA_BUF_WORDS],
        OP3F_ULONG req_out[OP3F_TA_BUF_WORDS],
        OP3F_ULONG resp_out[OP3F_TA_BUF_WORDS]);

    /* Execute a QSEE shared-buffer command (0x12 SET_DB, 0x14 GET_DB, 0x26 VALIDATE_AUTH):
     *   is_read_from_ta=0: copies buf[0..len) -> contiguous DMA buf -> TA cmd(phys, len)
     *   is_read_from_ta=1: TA cmd(phys, len) -> copies contiguous DMA buf -> buf[0..len) */
    OP3F_NTSTATUS (*ta_shbuf_cmd)(
        void *ctx,
        OP3F_ULONG cmd_id,
        OP3F_UCHAR *buf,
        OP3F_ULONG len,
        OP3F_BOOLEAN is_read_from_ta,
        OP3F_ULONG *out_ta_rc);

    /* Allocate / resize a scratch buffer in NonPagedPool (returns 0 on OOM) */
    OP3F_UCHAR *(*alloc_buf)(void *ctx, OP3F_ULONG size);
    void (*free_buf)(void *ctx, OP3F_UCHAR *ptr);
} OP3F_TA_OPS;

static inline void op3f_stage2_init(OP3F_STAGE2_STATE *s) {
    op3f_mem_zero(s, (OP3F_ULONG)sizeof(*s));
    s->NextTid = 1U;
}

static inline void op3f_stage2_cleanup(OP3F_STAGE2_STATE *s, const OP3F_TA_OPS *ops, void *ctx) {
    if (ops && ops->free_buf) {
        if (s->DbCache) { ops->free_buf(ctx, s->DbCache); s->DbCache = 0; }
        if (s->LoadBuf) { ops->free_buf(ctx, s->LoadBuf); s->LoadBuf = 0; }
    }
    op3f_mem_zero(s->HelloKeys, (OP3F_ULONG)sizeof(s->HelloKeys));
    s->DbCacheCap = 0U; s->DbCacheLen = 0U;
    s->LoadCap = 0U; s->LoadExpected = 0U; s->LoadReceived = 0U;
}

/* Remember a Hello key in RAM. Returns its slot. */
static inline OP3F_ULONG op3f_hello_key_put(OP3F_STAGE2_STATE *s, const OP3F_UCHAR *key, OP3F_ULONG len, const OP3F_UCHAR *key_id) {
    OP3F_ULONG slot = 0U;
    for (OP3F_ULONG i = 0U; i < OP3F_MAX_HELLO_KEYS; ++i) {
        if (!s->HelloKeys[i].InUse || op3f_mem_eq(s->HelloKeys[i].KeyId, key_id, 32U)) {
            slot = i;
            break;
        }
    }
    op3f_mem_zero(&s->HelloKeys[slot], (OP3F_ULONG)sizeof(s->HelloKeys[slot]));
    op3f_mem_copy(s->HelloKeys[slot].Key, key, len);
    op3f_mem_copy(s->HelloKeys[slot].KeyId, key_id, 32U);
    s->HelloKeys[slot].KeyLen = len;
    s->HelloKeys[slot].InUse  = 1U;
    s->HelloKeyNewest = slot;
    return slot;
}

/* Fill `out` with the newest key if it still has to be stored. Returns 1 when there is something to store. */
static inline OP3F_BOOLEAN op3f_hello_key_export(OP3F_STAGE2_STATE *s, OP3F_HELLO_KEY_STORE *out) {
    const OP3F_HELLO_KEY_SLOT *k = &s->HelloKeys[s->HelloKeyNewest % OP3F_MAX_HELLO_KEYS];
    if (!s->HelloKeySave || !k->InUse) return 0U;
    op3f_mem_zero(out, (OP3F_ULONG)sizeof(*out));
    out->Magic   = OP3F_HELLO_STORE_MAGIC;
    out->Version = OP3F_HELLO_STORE_VERSION;
    out->KeyLen  = k->KeyLen;
    op3f_mem_copy(out->Key, k->Key, k->KeyLen);
    op3f_mem_copy(out->KeyId, k->KeyId, 32U);
    s->HelloKeySave = 0U;
    return 1U;
}

/* Take a stored key back after a restart. Damaged data is ignored. */
static inline OP3F_BOOLEAN op3f_hello_key_import(OP3F_STAGE2_STATE *s, const OP3F_HELLO_KEY_STORE *in, OP3F_ULONG len) {
    OP3F_UCHAR id[32];
    if (len != (OP3F_ULONG)sizeof(*in) || in->Magic != OP3F_HELLO_STORE_MAGIC || in->Version != OP3F_HELLO_STORE_VERSION ||
        in->KeyLen == 0U || in->KeyLen > OP3F_HELLO_KEY_MAX_LEN) {
        return 0U;
    }
    op3f_sha256(in->Key, in->KeyLen, id);
    if (!op3f_mem_eq(id, in->KeyId, 32U)) return 0U;
    (void)op3f_hello_key_put(s, in->Key, in->KeyLen, id);
    return 1U;
}

static inline OP3F_NTSTATUS op3f_s2_simple_ta(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx,
    OP3F_ULONG cmd,
    OP3F_ULONG arg1,
    OP3F_ULONG *out_rc,
    OP3F_ULONG *out_req1)
{
    OP3F_ULONG req[OP3F_TA_BUF_WORDS];
    OP3F_ULONG req_out[OP3F_TA_BUF_WORDS];
    OP3F_ULONG resp[OP3F_TA_BUF_WORDS];
    op3f_mem_zero(req, (OP3F_ULONG)sizeof(req));
    req[0] = cmd;
    req[1] = arg1;
    OP3F_NTSTATUS st = ops->ta_exec(ctx, req, req_out, resp);
    s->LastTaCmd = cmd;
    s->LastTaRc  = (st == OP3F_STATUS_SUCCESS) ? resp[1] : (OP3F_ULONG)st;
    if (out_rc)   *out_rc   = resp[1];
    if (out_req1) *out_req1 = req_out[1];
    return st;
}

static inline void op3f_s2_rearm_wake(OP3F_STAGE2_STATE *s, const OP3F_TA_OPS *ops, void *ctx) {
    OP3F_ULONG wrc = 0U;
    (void)op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_FINGER_DETECT_INIT, 0U, &wrc, 0);
}

static inline OP3F_BOOLEAN op3f_s2_ensure_active_set(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx)
{
    if (s->ActiveSetConfigured) return 1U;
    OP3F_ULONG rc = 0xFFU;
    OP3F_NTSTATUS st = op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_SET_ACTIVE_FP_SET, 0U, &rc, 0);
    if (st == OP3F_STATUS_SUCCESS && rc == 0U) {
        s->ActiveSetConfigured = 1U;
        return 1U;
    }
    return 0U;
}

static inline OP3F_ULONG op3f_s2_get_or_assign_tid(OP3F_STAGE2_STATE *s, OP3F_ULONG slot) {
    if (slot >= OP3F_MAX_SLOTS) return 0U;
    if (s->SlotTid[slot] == 0U) {
        if (s->NextTid == 0U) s->NextTid = 1U;
        s->SlotTid[slot] = s->NextTid++;
    }
    return s->SlotTid[slot];
}

/* Query OP3 TA cmd 0x15 (GET_INDICES) -> fills slots[] and returns count (0..5) */
static inline OP3F_ULONG op3f_s2_get_indices(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx,
    OP3F_ULONG out_slots[OP3F_MAX_SLOTS])
{
    OP3F_ULONG req[OP3F_TA_BUF_WORDS];
    OP3F_ULONG resp[OP3F_TA_BUF_WORDS];
    op3f_mem_zero(req, (OP3F_ULONG)sizeof(req));
    req[0] = OP3F_TA_CMD_GET_INDICES;
    req[2] = OP3F_MAX_SLOTS;
    OP3F_NTSTATUS st = ops->ta_exec(ctx, req, 0, resp);
    s->LastTaCmd = OP3F_TA_CMD_GET_INDICES;
    if (st != OP3F_STATUS_SUCCESS) {
        s->LastTaRc = (OP3F_ULONG)st;
        return 0U;
    }
    OP3F_ULONG rc = resp[7]; /* +0x1C */
    s->LastTaRc = rc;
    if (rc != 0U) return 0U;
    OP3F_ULONG cnt = resp[6]; /* +0x18 */
    if (cnt > OP3F_MAX_SLOTS) cnt = OP3F_MAX_SLOTS;
    for (OP3F_ULONG i = 0U; i < cnt; ++i) {
        out_slots[i] = resp[1U + i]; /* +0x04..+0x17 */
    }
    return cnt;
}

/* Perform OP3 zero-key Gatekeeper HAT handshake (cmd 0x27 -> HMAC-SHA256 -> cmd 0x26)
 * so fpc_ta_end_enrol (0x46ea) sees ctx+0x10c0 == 1 and commits the template to ctx->db! */
static inline OP3F_BOOLEAN op3f_s2_validate_enrol_auth(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx)
{
    OP3F_ULONG req[OP3F_TA_BUF_WORDS];
    OP3F_ULONG req_out[OP3F_TA_BUF_WORDS];
    OP3F_ULONG resp[OP3F_TA_BUF_WORDS];
    op3f_mem_zero(req, (OP3F_ULONG)sizeof(req));
    req[0] = OP3F_TA_CMD_GET_HW_AUTH_CHALLENGE;
    OP3F_NTSTATUS st = ops->ta_exec(ctx, req, req_out, resp);
    s->LastTaCmd = OP3F_TA_CMD_GET_HW_AUTH_CHALLENGE;
    s->LastTaRc  = (st == OP3F_STATUS_SUCCESS) ? resp[1] : (OP3F_ULONG)st;
    if (st != OP3F_STATUS_SUCCESS || resp[1] != 0U) {
        s->AuthHandshakeFail++;
        return 0U;
    }
    /* cmd 0x27 writes 64-bit challenge into req_out[2..3] (op3_fpctzapp!0x37a2) */
    _Alignas(4) OP3F_UCHAR token[OP3F_HW_AUTH_TOKEN_LEN];
    op3f_build_hw_auth_token(req_out[2], req_out[3], 1U, 0U, token);

    OP3F_ULONG vrc = 0xFFU;
    st = ops->ta_shbuf_cmd(ctx, OP3F_TA_CMD_VALIDATE_AUTH_CHALLENGE, token, OP3F_HW_AUTH_TOKEN_LEN, 0U, &vrc);
    s->LastTaCmd = OP3F_TA_CMD_VALIDATE_AUTH_CHALLENGE;
    s->LastTaRc  = (st == OP3F_STATUS_SUCCESS) ? vrc : (OP3F_ULONG)st;
    if (st == OP3F_STATUS_SUCCESS && vrc == 0U) {
        s->AuthValidated = 1U;
        s->AuthHandshakeOk++;
        return 1U;
    }
    s->AuthValidated = 0U;
    s->AuthHandshakeFail++;
    return 0U;
}

/* Refresh s->DbCache with [OP3F_DB_META_HEADER | raw OP3 DB blob] from TA (cmd 0x13 + 0x14). */
static inline OP3F_BOOLEAN op3f_s2_refresh_db_cache(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx)
{
    OP3F_ULONG rc = 0xFFU, raw_sz = 0U;
    OP3F_NTSTATUS st = op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_GET_DB_BLOB_SIZE, 0U, &rc, &raw_sz);
    if (st != OP3F_STATUS_SUCCESS || rc != 0U) return 0U;
    if (raw_sz > OP3F_MAX_DB_BYTES - (OP3F_ULONG)sizeof(OP3F_DB_META_HEADER)) return 0U;

    OP3F_ULONG total = (OP3F_ULONG)sizeof(OP3F_DB_META_HEADER) + raw_sz;
    if (total > s->DbCacheCap) {
        OP3F_UCHAR *nb = ops->alloc_buf ? ops->alloc_buf(ctx, total) : 0;
        if (!nb) return 0U;
        if (s->DbCache && ops->free_buf) ops->free_buf(ctx, s->DbCache);
        s->DbCache = nb;
        s->DbCacheCap = total;
    }

    if (raw_sz > 0U) {
        OP3F_ULONG grc = 0xFFU;
        st = ops->ta_shbuf_cmd(
            ctx, OP3F_TA_CMD_GET_DB_BLOB,
            s->DbCache + sizeof(OP3F_DB_META_HEADER), raw_sz, 1U, &grc);
        s->LastTaCmd = OP3F_TA_CMD_GET_DB_BLOB;
        s->LastTaRc  = (st == OP3F_STATUS_SUCCESS) ? grc : (OP3F_ULONG)st;
        if (st != OP3F_STATUS_SUCCESS || grc != 0U) return 0U;
    }

    OP3F_DB_META_HEADER hdr;
    op3f_mem_zero(&hdr, (OP3F_ULONG)sizeof(hdr));
    hdr.Magic      = OP3F_DB_META_MAGIC;
    hdr.Version    = OP3F_DB_META_VERSION;
    hdr.Generation = s->DbGeneration;
    hdr.RawDbSize  = raw_sz;
    hdr.NextTid    = s->NextTid;
    OP3F_ULONG pop = 0U;
    for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
        hdr.SlotTid[i] = s->SlotTid[i];
        if (s->SlotTid[i] != 0U) pop++;
    }
    hdr.SlotCount   = pop;
    hdr.ExportedTid = 0U;
    op3f_mem_copy(s->DbCache, &hdr, (OP3F_ULONG)sizeof(hdr));
    s->DbCacheLen = total;
    return 1U;
}

/* Load a wrapped [OP3F_DB_META_HEADER | raw OP3 DB blob] into TA via cmd 0x12 (SET_TEMPLATE_DB).
 * If only_if_newer==1 (from WinBioStorageAdapter (10,0x03)), skips older snapshots so multi-finger
 * DBs are never overwritten by an earlier single-finger snapshot! */
static inline OP3F_BOOLEAN op3f_s2_apply_wrapped_db(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx,
    const OP3F_UCHAR *blob,
    OP3F_ULONG blob_len,
    OP3F_BOOLEAN only_if_newer)
{
    if (!blob || blob_len < (OP3F_ULONG)sizeof(OP3F_DB_META_HEADER)) return 0U;
    OP3F_DB_META_HEADER hdr;
    op3f_mem_copy(&hdr, blob, (OP3F_ULONG)sizeof(hdr));
    if (hdr.Magic != OP3F_DB_META_MAGIC || hdr.Version != OP3F_DB_META_VERSION) return 0U;
    if ((OP3F_ULONG)sizeof(OP3F_DB_META_HEADER) + hdr.RawDbSize > blob_len) return 0U;

    OP3F_ULONG cur_slots[OP3F_MAX_SLOTS];
    OP3F_ULONG cur_cnt = op3f_s2_get_indices(s, ops, ctx, cur_slots);
    if (only_if_newer && cur_cnt > 0U && hdr.Generation <= s->DbGeneration) {
        if (hdr.ExportedTid != 0U) {
            for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
                if (s->SlotTid[i] == hdr.ExportedTid) {
                    s->AllowedSlotMask |= (1U << i);
                    break;
                }
            }
        }
        return 1U; /* already have an equal-or-newer DB loaded in TZ */
    }

    if (hdr.RawDbSize > 0U) {
        /* Copy raw DB into mutable buffer if needed; ta_shbuf_cmd reads buf[0..RawDbSize) */
        OP3F_ULONG lrc = 0xFFU;
        OP3F_NTSTATUS st = ops->ta_shbuf_cmd(
            ctx, OP3F_TA_CMD_SET_TEMPLATE_DB,
            (OP3F_UCHAR *)(blob + sizeof(OP3F_DB_META_HEADER)),
            hdr.RawDbSize, 0U, &lrc);
        s->LastTaCmd = OP3F_TA_CMD_SET_TEMPLATE_DB;
        s->LastTaRc  = (st == OP3F_STATUS_SUCCESS) ? lrc : (OP3F_ULONG)st;
        if (st != OP3F_STATUS_SUCCESS || lrc != 0U) return 0U;
    }

    s->ActiveSetConfigured = 0U;
    (void)op3f_s2_ensure_active_set(s, ops, ctx);
    for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
        s->SlotTid[i] = hdr.SlotTid[i];
    }
    if (hdr.ExportedTid != 0U) {
        for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
            if (s->SlotTid[i] == hdr.ExportedTid) {
                s->AllowedSlotMask |= (1U << i);
                break;
            }
        }
    } else if (!only_if_newer) {
        /* Full secure.db restore via (4, 0x0B): all restored slots active until (1, 0x0A) */
        s->HasAllowedFilter = 0U;
        s->AllowedSlotMask  = 0U;
    }
    if (hdr.NextTid > s->NextTid) s->NextTid = hdr.NextTid;
    if (s->NextTid == 0U) s->NextTid = 1U;
    s->DbGeneration = hdr.Generation;
    s->DbLoadCount++;
    return 1U;
}

static inline void op3f_s2_reset_enrol_cache(OP3F_STAGE2_STATE *s) {
    s->CachedEnrolValid  = 0U;
    s->EnrollUiStep      = 0U;
    s->EnrolLastProgress = 0U;
    s->EnrolBadStreak    = 0U;
    s->EnrolSubTouches   = 0U;
    s->CachedEnrolHpSt   = 0;
    s->CachedEnrolRem    = 0U;
}

/*
 * Execute one OP3 TA cmd 0x04 ENROL step + cmd 0x30 GET_REMAINING_TOUCHES.
 * Caller MUST hold ta_mutex.
 * Binary-verified op3_fpctzapp.mbn!fpc_algo_enrol_10ccc (0x10d28..0x10dba):
 *   enrol_res=0: accepted image, progress 0..100
 *   enrol_res=1: r5==6 (num_images>=20 already reached -> COMPLETE hp_st=0)
 *   enrol_res=2: r5==7 (10 consecutive rejected images -> permanent session lockout hp_st=-1)
 *   enrol_res=3/4/5: low quality / low coverage / both -> non-fatal BAD_CAPTURE hp_st=4
 */
static inline void op3f_s2_exec_ta_enrol_step(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx,
    OP3F_ULONG *out_progress,
    OP3F_ULONG *out_enrol_res,
    OP3F_LONG  *out_hp_st,
    OP3F_ULONG *out_rem)
{
    OP3F_ULONG req[OP3F_TA_BUF_WORDS];
    OP3F_ULONG resp[OP3F_TA_BUF_WORDS];
    op3f_mem_zero(req, (OP3F_ULONG)sizeof(req));
    req[0] = OP3F_TA_CMD_ENROL;
    /* Binary-verified op3_fpctzapp.mbn!0x3310 & 0x4546 (cmp sl, #0x23; bhi):
     * req[1] MUST be >= 0x24 (sizeof(fpc_enroll_data_t)) or TA aborts with rc=0x0B! */
    req[1] = OP3F_TA_ENROL_DATA_BYTES;
    OP3F_NTSTATUS st = ops->ta_exec(ctx, req, 0, resp);
    s->LastTaCmd = OP3F_TA_CMD_ENROL;
    s->EnrolSubTouches++;

    OP3F_LONG  hp_st = -1;
    OP3F_ULONG rem_touches = 1U;
    OP3F_ULONG progress = 0U;
    OP3F_ULONG enrol_res = 0U;

    if (st == OP3F_STATUS_SUCCESS) {
        progress  = resp[1];  /* +0x04: 0..100 (0x64 = complete!) */
        enrol_res = resp[3];  /* +0x0C */
        OP3F_ULONG ta_rc = resp[11]; /* +0x2C: 0=OK */
        s->LastTaRc = ta_rc;
        s->EnrolLastProgress = (progress <= 100U) ? (OP3F_UCHAR)progress : 100U;

        OP3F_ULONG rreq[OP3F_TA_BUF_WORDS];
        OP3F_ULONG rresp[OP3F_TA_BUF_WORDS];
        op3f_mem_zero(rreq, (OP3F_ULONG)sizeof(rreq));
        rreq[0] = OP3F_TA_CMD_GET_REMAINING_TOUCHES;
        if (ops->ta_exec(ctx, rreq, 0, rresp) == OP3F_STATUS_SUCCESS && rresp[2] == 0U) {
            rem_touches = rresp[1];
        } else {
            rem_touches = (progress < 100U) ? ((100U - progress + 9U) / 10U) : 0U;
        }

        if (ta_rc != 0U || enrol_res == 2U) {
            hp_st = -1;
        } else if (progress >= 100U || enrol_res == 1U) {
            hp_st = 0; /* COMPLETE -> FpcEngineAdapter immediately calls (1, 0x02)! */
            rem_touches = 0U;
        } else if (enrol_res == 3U || enrol_res == 4U || enrol_res == 5U) {
            hp_st = 4; /* Non-fatal WINBIO_E_BAD_CAPTURE / POOR_QUALITY */
        } else {
            hp_st = 1; /* Good progress -> WINBIO_I_MORE_DATA */
            if (rem_touches == 0U) rem_touches = 1U;
        }
    } else {
        s->LastTaRc = (OP3F_ULONG)st;
    }

    if (out_progress)  *out_progress  = progress;
    if (out_enrol_res) *out_enrol_res = enrol_res;
    if (out_hp_st)     *out_hp_st     = hp_st;
    if (out_rem)       *out_rem       = rem_touches;
}

/*
 * Record a failed cmd 0x1B image capture (after retries) during enrollment.
 * While EnrollActive != 0, quietly absorbs the 1st and 2nd consecutive bad sub-touches
 * (returning 0U so capture_thread waits for finger lift & re-polls without prompting
 * "sensor is dirty"); emits OP3F_WINBIO_FP_POOR_QUALITY (returning 1U) on the 3rd+
 * consecutive bad sub-touch, or immediately when EnrollActive == 0 (Identify).
 */
static inline OP3F_BOOLEAN op3f_s2_on_enrol_capture_bad(OP3F_STAGE2_STATE *s) {
    if (!s || !s->EnrollActive) return 1U;
    if (s->EnrolBadStreak < 255U) s->EnrolBadStreak++;
    if (s->EnrolBadStreak < OP3F_ENROL_QUIET_BAD_LIMIT) {
        s->EnrolBadAbsorbed++;
        return 0U;
    }
    return 1U;
}

/*
 * Pace OP3 56x192 TA's 12-20 touches onto HP FpcEngineAdapter's hardcoded 6-sample budget
 * (WinBioDataModel MaxCaptures = GeneralSamples+1 = 7; initial Identify consumes 1 -> at most
 * 6 WINBIO_I_MORE_DATA returns allowed before 0x800704D3 ERROR_RETRY abort!).
 * Milestones {15, 30, 45, 60, 75, 90}% emit at most 6 WINBIO_I_MORE_DATA steps; UI step 6
 * stays inside the cancellable capture IRP until TA hits progress==100 -> hp_st=0 (S_OK).
 *
 * Quiet dirty-sensor retry during enrollment:
 *   - hp_st == 0 (progress>=100 or enrol_res==1): resets bad streak, emits immediately.
 *   - hp_st < 0  (ta_rc!=0 or enrol_res==2 TA 10-reject lockout): emits immediately.
 *   - hp_st == 4 (enrol_res==3/4/5 low quality/coverage): while EnrollActive != 0, absorbs
 *     consecutive bad sub-touches 1 and 2 (bad_streak < 3), emitting only on 3rd+ consecutive.
 *   - hp_st == 1 (accepted progress): resets bad streak to 0, emits only when milestone crossed.
 */
static inline OP3F_BOOLEAN op3f_s2_should_emit_enrol_step(
    OP3F_STAGE2_STATE *s,
    OP3F_LONG  hp_st,
    OP3F_ULONG progress,
    OP3F_ULONG *out_rem)
{
    static const OP3F_ULONG k_milestones[6] = { 15U, 30U, 45U, 60U, 75U, 90U };
    OP3F_UCHAR ui_step = s ? s->EnrollUiStep : 0U;
    if (hp_st == 0) {
        if (s) s->EnrolBadStreak = 0U;
        if (out_rem) *out_rem = 0U;
        return 1U;
    }
    if (hp_st < 0) {
        if (out_rem) *out_rem = (ui_step < 6U) ? (6U - (OP3F_ULONG)ui_step) : 1U;
        return 1U;
    }
    if (hp_st == 4) {
        if (s && s->EnrollActive) {
            if (s->EnrolBadStreak < 255U) s->EnrolBadStreak++;
            if (s->EnrolBadStreak < OP3F_ENROL_QUIET_BAD_LIMIT) {
                s->EnrolBadAbsorbed++;
                return 0U;
            }
        }
        if (out_rem) *out_rem = (ui_step < 6U) ? (6U - (OP3F_ULONG)ui_step) : 1U;
        return 1U;
    }
    if (s) s->EnrolBadStreak = 0U;
    if (ui_step < 6U && progress >= k_milestones[ui_step]) {
        if (out_rem) *out_rem = 6U - (OP3F_ULONG)ui_step;
        return 1U;
    }
    return 0U;
}

/*
 * Main Stage-2 IOCTL 0x00442014 (OP3F_IOCTL_HP_FPC_TZ_BRIDGE) Translator.
 * Caller MUST hold ta_mutex (serialized on passive worker / dispatch thread).
 * Note: in_buf and out_buf may alias (METHOD_BUFFERED SystemBuffer)!
 *       We read header fields before writing out_buf and copy chunk payloads carefully.
 */
static inline OP3F_NTSTATUS op3f_hp_bridge_dispatch(
    OP3F_STAGE2_STATE *s,
    const OP3F_TA_OPS *ops,
    void *ctx,
    const void *in_buf,
    OP3F_ULONG in_len,
    void *out_buf,
    OP3F_ULONG out_len,
    OP3F_ULONG *out_info)
{
    *out_info = 0U;
    if (!s || !ops || !ops->ta_exec || !in_buf || !out_buf || in_len < 8U || out_len < 12U) {
        return OP3F_STATUS_BUFFER_TOO_SMALL;
    }

    OP3F_ULONG target = op3f_rd_le32(in_buf, 0U);
    OP3F_ULONG cmd    = op3f_rd_le32(in_buf, 4U);
    s->BridgeTotal++;
    s->BridgeLastTargetCmd = (target << 16) | (cmd & 0xFFFFU);

    /* ---- TARGET 9: Lifecycle & Telemetry ---- */
    if (target == OP3F_HP_TARGET_LIFECYCLE) {
        if (cmd == OP3F_HP_CMD_LIFE_INIT) { /* (9, 0x02) Attach */
            OP3F_ULONG rc = 0xFFU;
            OP3F_NTSTATUS st = op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_INIT_SENSOR_CFG, 0U, &rc, 0);
            if (st == OP3F_STATUS_SUCCESS && rc == 0U) {
                (void)op3f_s2_ensure_active_set(s, ops, ctx);
                /* Sync any templates already in TZ RAM into SlotTid[] */
                OP3F_ULONG slots[OP3F_MAX_SLOTS];
                OP3F_ULONG cnt = op3f_s2_get_indices(s, ops, ctx, slots);
                for (OP3F_ULONG i = 0U; i < cnt; ++i) {
                    (void)op3f_s2_get_or_assign_tid(s, slots[i]);
                }
                op3f_s2_rearm_wake(s, ops, ctx);
            }
            OP3F_LONG hp_st = (st == OP3F_STATUS_SUCCESS && rc == 0U) ? 0 : -1;
            OP3F_ULONG resp_sz = (out_len < 0x14U) ? out_len : 0x14U;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)hp_st);
            s->BridgeLastStatus = hp_st;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }
        if (cmd == OP3F_HP_CMD_LIFE_DEINIT) { /* (9, 0x01) Detach */
            if (s->EnrollActive) {
                OP3F_ULONG erc = 0U;
                (void)op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_END_ENROL, 0U, &erc, 0);
                s->EnrollActive = 0U;
            }
            op3f_s2_reset_enrol_cache(s);
            op3f_s2_rearm_wake(s, ops, ctx);
            OP3F_ULONG resp_sz = (out_len < 0x14U) ? out_len : 0x14U;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, 0U);
            s->BridgeLastStatus = 0;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }
        if (cmd == OP3F_HP_CMD_LIFE_TELEMETRY) { /* (9, 0x03) ETW stats (0x42 B) */
            OP3F_ULONG resp_sz = (out_len < 0x42U) ? out_len : 0x42U;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, 0U);
            if (resp_sz >= 0x14U) op3f_wr_le16(out_buf, 0x12U, 0xFFFFU); /* -1 terminator */
            if (resp_sz >= 0x28U) op3f_wr_le16(out_buf, 0x26U, 0xFFFFU); /* -1 terminator */
            s->BridgeLastStatus = 0;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }
    }

    /* ---- TARGET 1: Core Biometric Enroll / Identify (0x38 B frames) ---- */
    if (target == OP3F_HP_TARGET_BIO) {
        OP3F_ULONG resp_sz = (out_len < 0x38U) ? out_len : 0x38U;

        if (cmd == OP3F_HP_CMD_BIO_BEGIN_ENROL) { /* (1, 0x00) CreateEnrollment */
            s->EnrolBeginCount++;
            if (s->EnrollActive) {
                OP3F_ULONG erc = 0U;
                (void)op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_END_ENROL, 0U, &erc, 0);
                s->EnrollActive = 0U;
            }
            (void)op3f_s2_ensure_active_set(s, ops, ctx);
            /* Zero-key HAT auth handshake so fpc_ta_end_enrol commits template to ctx->db! */
            OP3F_BOOLEAN auth_ok = op3f_s2_validate_enrol_auth(s, ops, ctx);
            OP3F_ULONG rc = 0xFFU;
            OP3F_NTSTATUS st = OP3F_STATUS_UNSUCCESSFUL;
            if (auth_ok) {
                st = op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_BEGIN_ENROL, 0U, &rc, 0);
            }
            OP3F_LONG hp_st = (auth_ok && st == OP3F_STATUS_SUCCESS && rc == 0U) ? 0 : -1;
            op3f_s2_reset_enrol_cache(s);
            s->EnrollActive = (hp_st == 0) ? 1U : 0U;

            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)hp_st);
            s->BridgeLastStatus = hp_st;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_BIO_ENROL) { /* (1, 0x01) UpdateEnrollment step */
            s->EnrolStepCount++;
            OP3F_LONG hp_st = -1;
            OP3F_ULONG rem_touches = 1U;
            if (s->CachedEnrolValid != 0U) {
                hp_st = s->CachedEnrolHpSt;
                rem_touches = s->CachedEnrolRem;
                s->CachedEnrolValid = 0U;
                if (hp_st == 1 && s->EnrollUiStep < 6U) {
                    s->EnrollUiStep++;
                }
            } else {
                OP3F_ULONG progress = 0U;
                OP3F_ULONG enrol_res = 0U;
                op3f_s2_exec_ta_enrol_step(s, ops, ctx, &progress, &enrol_res, &hp_st, &rem_touches);
                if (hp_st == 0 || hp_st == 1) {
                    s->EnrolBadStreak = 0U;
                }
                if (hp_st == 1 && s->EnrollUiStep < 6U) {
                    s->EnrollUiStep++;
                }
            }

            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)hp_st);
            if (resp_sz >= 0x10U) op3f_wr_le32(out_buf, 0x0CU, rem_touches);
            s->BridgeLastStatus = hp_st;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_BIO_END_ENROL) { /* (1, 0x02) EndEnrollment */
            /* NOTE: FpcEngineAdapter!0x100050d6 reads:
             *   resp[+0x08] = new non-zero template ID (tid)
             *   resp[+0x0C] = status (0 = OK!) */
            OP3F_ULONG slot_or_rc = 0xFFFFFFFFU;
            OP3F_NTSTATUS st = op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_END_ENROL, 0U, &slot_or_rc, 0);
            s->EnrollActive = 0U;
            s->AuthValidated = 0U;
            op3f_s2_reset_enrol_cache(s);

            OP3F_ULONG new_tid = 0U;
            OP3F_LONG hp_st = -1;
            if (st == OP3F_STATUS_SUCCESS && slot_or_rc < OP3F_MAX_SLOTS) {
                /* Verify slot actually persisted via GET_INDICES if possible */
                new_tid = op3f_s2_get_or_assign_tid(s, slot_or_rc);
                if (s->HasAllowedFilter) {
                    s->AllowedSlotMask |= (1U << slot_or_rc);
                }
                s->DbGeneration++;
                s->EnrolCompleteCount++;
                (void)op3f_s2_refresh_db_cache(s, ops, ctx);
                hp_st = 0;
            }
            op3f_s2_rearm_wake(s, ops, ctx);

            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, new_tid);
            if (resp_sz >= 0x10U) op3f_wr_le32(out_buf, 0x0CU, (OP3F_ULONG)hp_st);
            s->BridgeLastStatus = hp_st;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_BIO_IDENTIFY) { /* (1, 0x03) Identify */
            s->IdentifyCount++;
            s->LastTemplateUpdated = 0U;
            if (s->EnrollActive) {
                /* Discard any dangling enrollment abandoned via EngineAdapterDiscardEnrollment */
                OP3F_ULONG erc = 0U;
                (void)op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_END_ENROL, 0U, &erc, 0);
                s->EnrollActive = 0U;
                s->AuthValidated = 0U;
                op3f_s2_reset_enrol_cache(s);
            }
            (void)op3f_s2_ensure_active_set(s, ops, ctx);

            OP3F_ULONG slots[OP3F_MAX_SLOTS];
            OP3F_ULONG raw_cnt = op3f_s2_get_indices(s, ops, ctx, slots);
            OP3F_ULONG active_slots[OP3F_MAX_SLOTS];
            OP3F_ULONG cnt = 0U;
            for (OP3F_ULONG i = 0U; i < raw_cnt; ++i) {
                if (slots[i] < OP3F_MAX_SLOTS &&
                    (!s->HasAllowedFilter || (s->AllowedSlotMask & (1U << slots[i])) != 0U)) {
                    active_slots[cnt++] = slots[i];
                }
            }
            OP3F_LONG hp_st = 0;
            OP3F_ULONG matched_tid = 0U;

            if (cnt > 0U) {
                OP3F_ULONG breq[OP3F_TA_BUF_WORDS];
                OP3F_ULONG bresp[OP3F_TA_BUF_WORDS];
                op3f_mem_zero(breq, (OP3F_ULONG)sizeof(breq));
                breq[0] = OP3F_TA_CMD_BEGIN_IDENTIFY;
                for (OP3F_ULONG i = 0U; i < cnt; ++i) breq[1U + i] = active_slots[i];
                breq[6] = cnt; /* +0x18 */
                OP3F_NTSTATUS st = ops->ta_exec(ctx, breq, 0, bresp);
                s->LastTaCmd = OP3F_TA_CMD_BEGIN_IDENTIFY;
                s->LastTaRc  = (st == OP3F_STATUS_SUCCESS) ? bresp[1] : (OP3F_ULONG)st;

                if (st != OP3F_STATUS_SUCCESS || bresp[1] != 0U) {
                    hp_st = -1;
                } else {
                    OP3F_ULONG ireq[OP3F_TA_BUF_WORDS];
                    OP3F_ULONG iresp[OP3F_TA_BUF_WORDS];
                    op3f_mem_zero(ireq, (OP3F_ULONG)sizeof(ireq));
                    ireq[0] = OP3F_TA_CMD_IDENTIFY;
                    st = ops->ta_exec(ctx, ireq, 0, iresp);
                    s->LastTaCmd = OP3F_TA_CMD_IDENTIFY;
                    OP3F_ULONG irc = (st == OP3F_STATUS_SUCCESS) ? iresp[5] : (OP3F_ULONG)st; /* +0x14 */
                    s->LastTaRc = irc;

                    if (st != OP3F_STATUS_SUCCESS || irc != 0U) {
                        hp_st = -1;
                    } else {
                        OP3F_ULONG id_res  = iresp[1]; /* +0x04: 0=no_match, 1=match, 2=match+updated */
                        OP3F_ULONG id_slot = iresp[3]; /* +0x0C: remapped finger slot */
                        if ((id_res == 1U || id_res == 2U) && id_slot < OP3F_MAX_SLOTS) {
                            matched_tid = op3f_s2_get_or_assign_tid(s, id_slot);
                            s->IdentifyMatchCount++;
                            if (id_res == 2U) {
                                s->LastTemplateUpdated = 1U;
                                s->DbGeneration++;
                            }
                        }
                    }

                    /* Always END_IDENTIFY so TA commits any updated template & returns to IDLE */
                    OP3F_ULONG erc = 0U;
                    (void)op3f_s2_simple_ta(s, ops, ctx, OP3F_TA_CMD_END_IDENTIFY, 0U, &erc, 0);
                    if (s->LastTemplateUpdated) {
                        (void)op3f_s2_refresh_db_cache(s, ops, ctx);
                    }
                }
            }
            op3f_s2_rearm_wake(s, ops, ctx);

            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)hp_st);
            if (resp_sz >= 0x10U) op3f_wr_le32(out_buf, 0x0CU, matched_tid);
            s->BridgeLastStatus = hp_st;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_BIO_CHECK_UPDATED) { /* (1, 0x04) CheckTemplateUpdated */
            OP3F_ULONG updated = (OP3F_ULONG)s->LastTemplateUpdated;
            s->LastTemplateUpdated = 0U;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, 0U);
            if (resp_sz >= 0x10U) op3f_wr_le32(out_buf, 0x0CU, updated);
            s->BridgeLastStatus = 0;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_BIO_CLEAR_TEMPLATES) { /* (1, 0x0A) Reset load state */
            s->LoadExpected     = 0U;
            s->LoadReceived     = 0U;
            s->HasAllowedFilter = 1U;
            s->AllowedSlotMask  = 0U;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, 0U);
            s->BridgeLastStatus = 0;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }
    }

    /* ---- TARGET 4: Encrypted secure.db Save/Load (chunked 0xFFF8 B) ---- */
    if (target == OP3F_HP_TARGET_SECURE_DB) {
        if (cmd == OP3F_HP_CMD_DB_GET_SIZE) { /* (4, 0x09) Get DB size */
            OP3F_BOOLEAN ok = op3f_s2_refresh_db_cache(s, ops, ctx);
            s->DbReadCursor = 0U;
            if (ok) s->DbSaveCount++;
            OP3F_LONG hp_st = ok ? 0 : -1;
            OP3F_ULONG resp_sz = (out_len < 0x38U) ? out_len : 0x38U;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)hp_st);
            if (resp_sz >= 0x10U) op3f_wr_le32(out_buf, 0x0CU, ok ? s->DbCacheLen : 0U);
            s->BridgeLastStatus = hp_st;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_DB_READ_CHUNK) { /* (4, 0x0C) Read next chunk at out+0x10 */
            if (out_len < 0x10U) return OP3F_STATUS_BUFFER_TOO_SMALL;
            OP3F_ULONG avail = (s->DbCache && s->DbReadCursor < s->DbCacheLen)
                ? (s->DbCacheLen - s->DbReadCursor) : 0U;
            OP3F_ULONG max_out = out_len - 0x10U;
            OP3F_ULONG take = avail;
            if (take > OP3F_HP_MAX_CHUNK_BYTES) take = OP3F_HP_MAX_CHUNK_BYTES;
            if (take > max_out) take = max_out;

            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, take);
            op3f_wr_le32(out_buf, 0x0CU, take);
            if (take > 0U) {
                op3f_mem_copy((OP3F_UCHAR *)out_buf + 0x10U, s->DbCache + s->DbReadCursor, take);
                s->DbReadCursor += take;
            }
            s->BridgeLastStatus = (OP3F_LONG)take;
            *out_info = 0x10U + take;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_DB_WRITE_CHUNK) { /* (4, 0x0B) Write chunk from in+0x10 */
            if (in_len < 0x10U) return OP3F_STATUS_BUFFER_TOO_SMALL;
            OP3F_ULONG total_sz = op3f_rd_le32(in_buf, 0x0CU);
            OP3F_LONG hp_st = 0;

            if (total_sz == 0U || total_sz > OP3F_MAX_DB_BYTES) {
                hp_st = -1;
            } else {
                if (s->LoadExpected != total_sz || s->LoadReceived >= total_sz) {
                    s->LoadExpected = total_sz;
                    s->LoadReceived = 0U;
                }
                if (total_sz > s->LoadCap) {
                    OP3F_UCHAR *nb = ops->alloc_buf ? ops->alloc_buf(ctx, total_sz) : 0;
                    if (!nb) {
                        hp_st = -1;
                    } else {
                        if (s->LoadBuf && ops->free_buf) ops->free_buf(ctx, s->LoadBuf);
                        s->LoadBuf = nb;
                        s->LoadCap = total_sz;
                    }
                }
                if (hp_st == 0) {
                    OP3F_ULONG rem = total_sz - s->LoadReceived;
                    OP3F_ULONG chunk = rem;
                    if (chunk > OP3F_HP_MAX_CHUNK_BYTES) chunk = OP3F_HP_MAX_CHUNK_BYTES;
                    if (chunk > in_len - 0x10U) chunk = in_len - 0x10U;
                    op3f_mem_copy(s->LoadBuf + s->LoadReceived, (const OP3F_UCHAR *)in_buf + 0x10U, chunk);
                    s->LoadReceived += chunk;
                    if (s->LoadReceived >= total_sz) {
                        hp_st = op3f_s2_apply_wrapped_db(s, ops, ctx, s->LoadBuf, total_sz, 0U) ? 0 : -1;
                        s->LoadExpected = 0U;
                        s->LoadReceived = 0U;
                    }
                }
            }

            OP3F_ULONG resp_sz = (out_len < 0x10U) ? out_len : 0x10U;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)hp_st);
            s->BridgeLastStatus = hp_st;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }
    }

    /* ---- TARGET 10 (0x0A): Template Export/Load + Windows Hello CreateKey/HMAC ---- */
    if (target == OP3F_HP_TARGET_TEMPLATE_CRYPTO) {
        if (cmd == OP3F_HP_CMD_TPL_BIND_OWNER) { /* (10, 0x02) CommitEnrollment owner SID */
            OP3F_ULONG resp_sz = (out_len < 0x2CU) ? out_len : 0x2CU;
            op3f_mem_zero(out_buf, resp_sz);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, 0U);
            s->BridgeLastStatus = 0;
            *out_info = resp_sz;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_TPL_EXPORT) { /* (10, 0x04) ExportTemplate */
            if (in_len < 0x18U || out_len < 0x2CU) return OP3F_STATUS_BUFFER_TOO_SMALL;
            OP3F_ULONG tid       = op3f_rd_le32(in_buf, 0x0CU);
            OP3F_ULONG req_chunk = op3f_rd_le32(in_buf, 0x14U);

            if (req_chunk == 0U) {
                /* First call: refresh DB blob, stamp ExportedTid, return total length in resp[+8] */
                OP3F_BOOLEAN ok = op3f_s2_refresh_db_cache(s, ops, ctx);
                if (ok && s->DbCache && s->DbCacheLen >= (OP3F_ULONG)sizeof(OP3F_DB_META_HEADER)) {
                    op3f_wr_le32(s->DbCache, 0x2CU, tid);
                }
                s->ExportTid    = tid;
                s->ExportCursor = 0U;
                OP3F_LONG ret = ok ? (OP3F_LONG)s->DbCacheLen : -1;
                op3f_mem_zero(out_buf, 0x2CU);
                op3f_wr_le32(out_buf, 0U, target);
                op3f_wr_le32(out_buf, 4U, cmd);
                op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)ret);
                s->BridgeLastStatus = ret;
                *out_info = 0x2CU;
                return OP3F_STATUS_SUCCESS;
            }

            /* Chunk call: copy req_chunk bytes at out + 0x2C, set resp[+0x10] = 0x2C */
            OP3F_ULONG avail = (s->DbCache && s->ExportCursor < s->DbCacheLen)
                ? (s->DbCacheLen - s->ExportCursor) : 0U;
            OP3F_ULONG max_out = out_len - 0x2CU;
            OP3F_ULONG take = req_chunk;
            if (take > avail) take = avail;
            if (take > OP3F_HP_MAX_CHUNK_BYTES) take = OP3F_HP_MAX_CHUNK_BYTES;
            if (take > max_out) take = max_out;

            op3f_mem_zero(out_buf, 0x2CU);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, take);
            op3f_wr_le32(out_buf, 0x0CU, tid);
            op3f_wr_le32(out_buf, 0x10U, 0x2CU); /* data offset in out_buf (FpcEngineAdapter!0x100058b4) */
            op3f_wr_le32(out_buf, 0x14U, take);
            if (take > 0U) {
                op3f_mem_copy((OP3F_UCHAR *)out_buf + 0x2CU, s->DbCache + s->ExportCursor, take);
                s->ExportCursor += take;
            }
            s->BridgeLastStatus = (OP3F_LONG)take;
            *out_info = 0x2CU + take;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_TPL_LOAD) { /* (10, 0x03) LoadTemplate from WinBioStorageAdapter */
            if (in_len < 0x10U || out_len < 0x2CU) return OP3F_STATUS_BUFFER_TOO_SMALL;
            OP3F_ULONG total_sz = op3f_rd_le32(in_buf, 0x0CU);
            OP3F_LONG hp_st = 0;

            if (total_sz == 0U) {
                /* Prepare call (FpcEngineAdapter!0x10002afc) */
                s->LoadExpected = 0U;
                s->LoadReceived = 0U;
            } else if (total_sz > OP3F_MAX_DB_BYTES) {
                hp_st = -1;
            } else {
                if (s->LoadExpected != total_sz || s->LoadReceived >= total_sz) {
                    s->LoadExpected = total_sz;
                    s->LoadReceived = 0U;
                }
                if (total_sz > s->LoadCap) {
                    OP3F_UCHAR *nb = ops->alloc_buf ? ops->alloc_buf(ctx, total_sz) : 0;
                    if (!nb) {
                        hp_st = -1;
                    } else {
                        if (s->LoadBuf && ops->free_buf) ops->free_buf(ctx, s->LoadBuf);
                        s->LoadBuf = nb;
                        s->LoadCap = total_sz;
                    }
                }
                if (hp_st == 0) {
                    OP3F_ULONG rem = total_sz - s->LoadReceived;
                    OP3F_ULONG chunk = rem;
                    if (chunk > OP3F_HP_MAX_CHUNK_BYTES) chunk = OP3F_HP_MAX_CHUNK_BYTES;
                    if (chunk > in_len - 0x10U) chunk = in_len - 0x10U;
                    op3f_mem_copy(s->LoadBuf + s->LoadReceived, (const OP3F_UCHAR *)in_buf + 0x10U, chunk);
                    s->LoadReceived += chunk;
                    if (s->LoadReceived >= total_sz) {
                        /* Only overwrite TZ DB if newer or TZ DB is currently empty! */
                        (void)op3f_s2_apply_wrapped_db(s, ops, ctx, s->LoadBuf, total_sz, 1U);
                        s->LoadExpected = 0U;
                        s->LoadReceived = 0U;
                    }
                }
            }

            op3f_mem_zero(out_buf, 0x2CU);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)hp_st);
            s->BridgeLastStatus = hp_st;
            *out_info = 0x2CU;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_TPL_CREATE_KEY) { /* (10, 0x00) EngineAdapterCreateKey */
            if (in_len < 0x2CU || out_len < 0x2CU) return OP3F_STATUS_BUFFER_TOO_SMALL;
            OP3F_ULONG out_off = op3f_rd_le32(in_buf, 0x0CU);
            OP3F_ULONG out_cap = op3f_rd_le32(in_buf, 0x10U);
            OP3F_ULONG key_off = op3f_rd_le32(in_buf, 0x14U);
            OP3F_ULONG key_len = op3f_rd_le32(in_buf, 0x18U);

            if (key_len == 0U || key_len > OP3F_HELLO_KEY_MAX_LEN ||
                key_off > in_len || key_len > in_len - key_off) {
                op3f_mem_zero(out_buf, 0x2CU);
                op3f_wr_le32(out_buf, 0U, target);
                op3f_wr_le32(out_buf, 4U, cmd);
                op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)-1);
                s->BridgeLastStatus = -1;
                *out_info = 0x2CU;
                return OP3F_STATUS_SUCCESS;
            }
            if (out_cap < 32U) {
                /* Binary-verified FpcEngineAdapter!0x100068be..0x100068c2 & 0x100069ac:
                 * When resp[+8] > 0, FpcEngineAdapter returns WINBIO_E_KEY_IDENTIFIER_BUFFER_TOO_SMALL
                 * AND writes *KeyIdentifierSize = resp[+8] (NOT resp[+0x10], which is WPP trace only)! */
                op3f_mem_zero(out_buf, 0x2CU);
                op3f_wr_le32(out_buf, 0U, target);
                op3f_wr_le32(out_buf, 4U, cmd);
                op3f_wr_le32(out_buf, 8U, 32U);
                op3f_wr_le32(out_buf, 0x10U, 32U);
                s->BridgeLastStatus = 32;
                *out_info = 0x2CU;
                return OP3F_STATUS_SUCCESS;
            }
            if (out_off < 0x2CU || out_off > out_len || 32U > out_len - out_off) {
                op3f_mem_zero(out_buf, 0x2CU);
                op3f_wr_le32(out_buf, 0U, target);
                op3f_wr_le32(out_buf, 4U, cmd);
                op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)-1);
                s->BridgeLastStatus = -1;
                *out_info = 0x2CU;
                return OP3F_STATUS_SUCCESS;
            }

            /* Copy key before mutating out_buf (in_buf and out_buf alias under METHOD_BUFFERED!) */
            OP3F_UCHAR key_copy[OP3F_HELLO_KEY_MAX_LEN];
            OP3F_UCHAR key_id[32];
            op3f_mem_copy(key_copy, (const OP3F_UCHAR *)in_buf + key_off, key_len);
            op3f_sha256(key_copy, key_len, key_id);

            (void)op3f_hello_key_put(s, key_copy, key_len, key_id);
            s->HelloKeySave = 1U;
            op3f_mem_zero(key_copy, (OP3F_ULONG)sizeof(key_copy));

            op3f_mem_zero(out_buf, out_off + 32U);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, 0U);
            op3f_wr_le32(out_buf, 0x0CU, out_off);
            op3f_wr_le32(out_buf, 0x10U, 32U);
            op3f_mem_copy((OP3F_UCHAR *)out_buf + out_off, key_id, 32U);
            s->BridgeLastStatus = 0;
            *out_info = out_off + 32U;
            return OP3F_STATUS_SUCCESS;
        }

        if (cmd == OP3F_HP_CMD_TPL_IDENTIFY_HMAC) { /* (10, 0x01) IdentifyFeatureSetSecure */
            if (in_len < 0x2CU || out_len < 0x2CU) return OP3F_STATUS_BUFFER_TOO_SMALL;
            OP3F_ULONG sid_off   = op3f_rd_le32(in_buf, 0x0CU);
            OP3F_ULONG sid_len   = op3f_rd_le32(in_buf, 0x10U);
            OP3F_ULONG kid_off   = op3f_rd_le32(in_buf, 0x14U);
            OP3F_ULONG kid_len   = op3f_rd_le32(in_buf, 0x18U);
            OP3F_ULONG nonce_off = op3f_rd_le32(in_buf, 0x1CU);
            OP3F_ULONG nonce_len = op3f_rd_le32(in_buf, 0x20U);
            OP3F_ULONG hmac_off  = op3f_rd_le32(in_buf, 0x24U);
            OP3F_ULONG hmac_len  = op3f_rd_le32(in_buf, 0x28U);

            if (sid_len == 0U || sid_len > 128U || sid_off > in_len || sid_len > in_len - sid_off ||
                kid_len != 32U || kid_off > in_len || kid_len > in_len - kid_off ||
                nonce_len == 0U || nonce_len > 128U || nonce_off > in_len || nonce_len > in_len - nonce_off ||
                hmac_len < 32U || hmac_off < 0x2CU || hmac_off > out_len || 32U > out_len - hmac_off) {
                op3f_mem_zero(out_buf, 0x2CU);
                op3f_wr_le32(out_buf, 0U, target);
                op3f_wr_le32(out_buf, 4U, cmd);
                op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)-1);
                s->BridgeLastStatus = -1;
                *out_info = 0x2CU;
                return OP3F_STATUS_SUCCESS;
            }

            /* Copy inputs before writing out_buf (METHOD_BUFFERED aliasing!) */
            OP3F_UCHAR sid_copy[128];
            OP3F_UCHAR kid_copy[32];
            OP3F_UCHAR nonce_copy[128];
            op3f_mem_copy(sid_copy,   (const OP3F_UCHAR *)in_buf + sid_off,   sid_len);
            op3f_mem_copy(kid_copy,   (const OP3F_UCHAR *)in_buf + kid_off,   32U);
            op3f_mem_copy(nonce_copy, (const OP3F_UCHAR *)in_buf + nonce_off, nonce_len);

            OP3F_LONG found = -1;
            for (OP3F_ULONG i = 0U; i < OP3F_MAX_HELLO_KEYS; ++i) {
                if (s->HelloKeys[i].InUse && op3f_mem_eq(s->HelloKeys[i].KeyId, kid_copy, 32U)) {
                    found = (OP3F_LONG)i;
                    break;
                }
            }

            if (found < 0) {
                /* -10 -> FpcEngineAdapter!0x10006c1e maps to WINBIO_E_KEY_NOT_FOUND (0x80098052) */
                op3f_mem_zero(out_buf, 0x2CU);
                op3f_wr_le32(out_buf, 0U, target);
                op3f_wr_le32(out_buf, 4U, cmd);
                op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)-10);
                s->BridgeLastStatus = -10;
                *out_info = 0x2CU;
                return OP3F_STATUS_SUCCESS;
            }

            OP3F_UCHAR sig[32];
            op3f_compute_winbio_auth_hmac(
                s->HelloKeys[found].Key, s->HelloKeys[found].KeyLen,
                sid_copy, sid_len, nonce_copy, nonce_len, sig);

            op3f_mem_zero(out_buf, hmac_off + 32U);
            op3f_wr_le32(out_buf, 0U, target);
            op3f_wr_le32(out_buf, 4U, cmd);
            op3f_wr_le32(out_buf, 8U, 0U);
            op3f_wr_le32(out_buf, 0x24U, hmac_off);
            op3f_wr_le32(out_buf, 0x28U, 32U);
            op3f_mem_copy((OP3F_UCHAR *)out_buf + hmac_off, sig, 32U);
            s->BridgeLastStatus = 0;
            *out_info = hmac_off + 32U;
            return OP3F_STATUS_SUCCESS;
        }
    }

    /* ---- TARGET 6 (Optional debug RetrieveImage): cleanly disabled like release TA ---- */
    if (target == OP3F_HP_TARGET_DEBUG_IMG) {
        OP3F_ULONG resp_sz = (out_len < 0x14U) ? out_len : 0x14U;
        op3f_mem_zero(out_buf, resp_sz);
        op3f_wr_le32(out_buf, 0U, target);
        op3f_wr_le32(out_buf, 4U, cmd);
        op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)-1);
        s->BridgeLastStatus = -1;
        *out_info = resp_sz;
        return OP3F_STATUS_SUCCESS;
    }

    /* Unknown (target, cmd): return clean -1 in resp[+8] */
    OP3F_ULONG resp_sz = (out_len < 0x10U) ? out_len : 0x10U;
    op3f_mem_zero(out_buf, resp_sz);
    op3f_wr_le32(out_buf, 0U, target);
    op3f_wr_le32(out_buf, 4U, cmd);
    op3f_wr_le32(out_buf, 8U, (OP3F_ULONG)-1);
    s->BridgeLastStatus = -1;
    *out_info = resp_sz;
    return OP3F_STATUS_SUCCESS;
}

#endif /* OP3FPCWBDI_ABI_H */
