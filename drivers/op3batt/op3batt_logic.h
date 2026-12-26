/*
 * op3batt_logic.h — Shared, host-testable battery logic and binary-verified
 * ARM32 W10M BATTC.SYS ABI structures for OnePlus 3 (MSM8996 / BQ27541 / PMI8994).
 *
 * Battery / Charger / Fuel-Gauge hardware telemetry is 100% READ-ONLY:
 *  - Primary fuel gauge : TI BQ27541 @ I2C 0x55 on BLSP1 QUP6 (0x0757A000)
 *  - Charger / online   : PMI8994 SMBCHG_MISC (PPID 0x0216), SMBCHG_CHGR (0x0210),
 *                         SMBCHG_BAT_IF (0x0212) via read-only SPMI Observer
 *  - Fallback gauge     : PMI8994 FG_SOC (PPID 0x0240) via read-only SPMI Observer
 *  - Zero access to PPID 0x0213 (USBIN) or 0x02A3 (MPP4 button LED, owned by op3touch.sys)
 *  - Zero writes to charger, VREG, or fuel-gauge registers; stock OP3 3000 mAh limits
 *
 * Physical top-left RGB charging LED (v3 two-tier, strictly transition-gated):
 *  - Tier 1: HWN0 (ACPI\QCOM24A3\0) IOCTL_HWN_SET_STATE (0x00228000)
 *  - Tier 2: Direct PMI8994 SPMI CHNLS fallback ONLY on verified LED PPIDs
 *            0x03B1 (LPG1 Blue), 0x03B2 (LPG2 Green), 0x03B3 (LPG3 Red),
 *            and 0x03D0 (RGB_LED) if Tier 1 returns an error.
 */

#ifndef OP3BATT_LOGIC_H
#define OP3BATT_LOGIC_H

#include <stdint.h>

typedef int32_t  OP3B_NTSTATUS;
typedef uint8_t  OP3B_BOOLEAN;
typedef uint8_t  OP3B_UCHAR;
typedef uint16_t OP3B_USHORT;
typedef uint16_t OP3B_WCHAR;
typedef uint32_t OP3B_ULONG;
typedef int32_t  OP3B_LONG;

#define OP3B_STATUS_SUCCESS                 ((OP3B_NTSTATUS)0x00000000L)
#define OP3B_STATUS_NO_SUCH_DEVICE          ((OP3B_NTSTATUS)0xC000000EL)
#define OP3B_STATUS_INVALID_DEVICE_REQUEST  ((OP3B_NTSTATUS)0xC0000010L)
#define OP3B_STATUS_BUFFER_TOO_SMALL        ((OP3B_NTSTATUS)0xC0000023L)
#define OP3B_STATUS_NOT_SUPPORTED           ((OP3B_NTSTATUS)0xC00000BBL)

/* ---- Windows Battery Class constants (verified against W10M 10.0.14393.953 BATTC.SYS) ---- */
#define OP3B_BATTERY_TAG_INVALID            0U
#define OP3B_BATTERY_TAG_DEFAULT            1U

#define OP3B_BATTERY_SYSTEM_BATTERY         0x80000000U
#define OP3B_BATTERY_CAPACITY_RELATIVE      0x40000000U

#define OP3B_BATTERY_POWER_ON_LINE          0x00000001U
#define OP3B_BATTERY_DISCHARGING            0x00000002U
#define OP3B_BATTERY_CHARGING               0x00000004U
#define OP3B_BATTERY_CRITICAL               0x00000008U

#define OP3B_BATTERY_UNKNOWN_CAPACITY       0xFFFFFFFFU
#define OP3B_BATTERY_UNKNOWN_VOLTAGE        0xFFFFFFFFU
#define OP3B_BATTERY_UNKNOWN_TIME           0xFFFFFFFFU
#define OP3B_BATTERY_UNKNOWN_RATE           ((OP3B_LONG)0x80000000U)

typedef enum {
    Op3BatteryInformation            = 0,
    Op3BatteryGranularityInformation = 1,
    Op3BatteryTemperature            = 2,
    Op3BatteryEstimatedTime          = 3,
    Op3BatteryDeviceName             = 4,
    Op3BatteryManufactureDate        = 5,
    Op3BatteryManufactureName        = 6,
    Op3BatteryUniqueID               = 7,
    Op3BatterySerialNumber           = 8
} OP3B_QUERY_INFO_LEVEL;

/* Binary-verified in battc!0x11d0a (0x24 = 36 bytes) and battc!0x11d28..0x11e6a */
typedef struct {
    OP3B_ULONG Capabilities;        /* +0x00 */
    OP3B_UCHAR Technology;          /* +0x04 (1 = secondary rechargeable) */
    OP3B_UCHAR Reserved[3];         /* +0x05..0x07 */
    OP3B_UCHAR Chemistry[4];        /* +0x08 ("LION") */
    OP3B_ULONG DesignedCapacity;    /* +0x0C (mWh) */
    OP3B_ULONG FullChargedCapacity; /* +0x10 (mWh) */
    OP3B_ULONG DefaultAlert1;       /* +0x14 (mWh, critical warning) */
    OP3B_ULONG DefaultAlert2;       /* +0x18 (mWh, low warning) */
    OP3B_ULONG CriticalBias;        /* +0x1C (mWh) */
    OP3B_ULONG CycleCount;          /* +0x20 */
} OP3B_BATTERY_INFORMATION;

/* Binary-verified in battc!0x11cfe (8 bytes per entry, up to 4 entries) */
typedef struct {
    OP3B_ULONG Granularity;         /* +0x00 (mWh) */
    OP3B_ULONG Capacity;            /* +0x04 (mWh) */
} OP3B_BATTERY_REPORTING_SCALE;

/* Binary-verified in battc!0x11cc2..0x11cd4 (4 bytes) */
typedef struct {
    OP3B_UCHAR  Day;                /* +0x00 */
    OP3B_UCHAR  Month;              /* +0x01 */
    OP3B_USHORT Year;               /* +0x02 */
} OP3B_BATTERY_MANUFACTURE_DATE;

/* Binary-verified in battc!0x17268 & battc!0x17378..0x17386 (16 bytes) */
typedef struct {
    OP3B_ULONG PowerState;          /* +0x00 */
    OP3B_ULONG Capacity;            /* +0x04 (mWh) */
    OP3B_ULONG Voltage;             /* +0x08 (mV) */
    OP3B_LONG  Rate;                /* +0x0C (signed mW, >0 chg, <0 dsg) */
} OP3B_BATTERY_STATUS;

/* Binary-verified in battc!0x171d8..0x171e4 & battc!0x17426..0x17430 (12 bytes) */
typedef struct {
    OP3B_ULONG PowerState;          /* +0x00 */
    OP3B_ULONG LowCapacity;         /* +0x04 */
    OP3B_ULONG HighCapacity;        /* +0x08 */
} OP3B_BATTERY_NOTIFY;

_Static_assert(sizeof(OP3B_BATTERY_INFORMATION) == 0x24U, "BATTERY_INFORMATION must be 0x24 bytes");
_Static_assert(__builtin_offsetof(OP3B_BATTERY_INFORMATION, Chemistry) == 0x08U, "Chemistry at +0x08");
_Static_assert(__builtin_offsetof(OP3B_BATTERY_INFORMATION, DesignedCapacity) == 0x0CU, "DesignedCapacity at +0x0C");
_Static_assert(__builtin_offsetof(OP3B_BATTERY_INFORMATION, FullChargedCapacity) == 0x10U, "FullChargedCapacity at +0x10");
_Static_assert(__builtin_offsetof(OP3B_BATTERY_INFORMATION, CycleCount) == 0x20U, "CycleCount at +0x20");
_Static_assert(sizeof(OP3B_BATTERY_REPORTING_SCALE) == 0x08U, "BATTERY_REPORTING_SCALE must be 8 bytes");
_Static_assert(sizeof(OP3B_BATTERY_MANUFACTURE_DATE) == 0x04U, "BATTERY_MANUFACTURE_DATE must be 4 bytes");
_Static_assert(sizeof(OP3B_BATTERY_STATUS) == 0x10U, "BATTERY_STATUS must be 16 bytes");
_Static_assert(sizeof(OP3B_BATTERY_NOTIFY) == 0x0CU, "BATTERY_NOTIFY must be 12 bytes");

/* ---- OnePlus 3 stock battery physical parameters (from OP3 DTB qcom,op-3000mah) ---- */
#define OP3B_DESIGN_CAPACITY_MAH            3000U
#define OP3B_NOMINAL_VOLTAGE_MV             3850U
#define OP3B_DESIGN_CAPACITY_MWH            ((OP3B_DESIGN_CAPACITY_MAH * OP3B_NOMINAL_VOLTAGE_MV) / 1000U) /* 11550 mWh */
#define OP3B_MIN_VALID_MAH                  500U
#define OP3B_MAX_VALID_MAH                  6000U
#define OP3B_MIN_VALID_VOLT_MV              2500U
#define OP3B_MAX_VALID_VOLT_MV              4600U
#define OP3B_MAX_ABS_CURR_MA                8000
#define OP3B_MIN_VALID_TEMP_01K             2230U  /* -50.0 C */
#define OP3B_MAX_VALID_TEMP_01K             3730U  /* +100.0 C */
#define OP3B_CRITICAL_SOC_PCT               3U
#define OP3B_CRITICAL_VOLT_MAX_MV           3450U
#define OP3B_MAX_STALE_BQ_POLLS             3U

/* ---- TI BQ27541 standard register map (16-bit LE read-only) ---- */
#define OP3B_BQ_I2C_ADDR                    0x55U
#define OP3B_BQ_REG_TEMP                    0x06U  /* 0.1 K */
#define OP3B_BQ_REG_VOLT                    0x08U  /* mV */
#define OP3B_BQ_REG_FLAGS                   0x0AU
#define OP3B_BQ_REG_RM                      0x10U  /* mAh */
#define OP3B_BQ_REG_FCC                     0x12U  /* mAh */
#define OP3B_BQ_REG_AI                      0x14U  /* signed mA (+ chg, - dsg) */
#define OP3B_BQ_REG_CC                      0x2AU  /* cycle count */
#define OP3B_BQ_REG_SOC                     0x2CU  /* 0..100 % */
#define OP3B_BQ_REG_DC                      0x3CU  /* design capacity mAh */

#define OP3B_BQ_FLAG_DSG                    0x0001U
#define OP3B_BQ_FLAG_SOCF                   0x0002U
#define OP3B_BQ_FLAG_SOC1                   0x0004U
#define OP3B_BQ_FLAG_FC                     0x0200U

/* ---- PMI8994 SMBCHG / FG read-only register constants (verified from qpnp-smbcharger.c & qpnp-fg.c) ---- */
#define OP3B_PPID_SMBCHG_CHGR               0x0210U
#define OP3B_PPID_SMBCHG_BAT_IF             0x0212U
#define OP3B_PPID_SMBCHG_MISC               0x0216U
#define OP3B_PPID_FG_SOC                    0x0240U

#define OP3B_REG_CHGR_STS                   0x0EU
#define OP3B_REG_INT_RT_STS                 0x10U
#define OP3B_REG_BAT_PRES_STATUS            0x08U
#define OP3B_REG_MISC_IDEV_STS              0x08U
#define OP3B_REG_FG_MONOTONIC_SOC           0x09U

#define OP3B_CHGR_RT_CHG_INHIBIT            0x02U
#define OP3B_CHGR_RT_BAT_TCC_REACHED        0x80U
#define OP3B_CHGR_STS_HOLD_OFF              0x08U
#define OP3B_CHGR_STS_TYPE_SHIFT            1U
#define OP3B_CHGR_STS_TYPE_MASK             0x03U
#define OP3B_BAT_PRES_BIT                   0x80U
#define OP3B_MISC_RT_POWER_OK               0x01U

/* ---- Raw hardware sample input to pure state machine ---- */
typedef struct {
    OP3B_UCHAR  bq_valid;
    OP3B_USHORT bq_soc;         /* 0..100 */
    OP3B_USHORT bq_volt_mv;     /* mV */
    int16_t     bq_curr_ma;     /* signed mA (+ chg, - dsg) */
    OP3B_USHORT bq_temp_01k;    /* 0.1 K */
    OP3B_USHORT bq_rm_mah;      /* mAh */
    OP3B_USHORT bq_fcc_mah;     /* mAh */
    OP3B_USHORT bq_dc_mah;      /* mAh (0 if unread) */
    OP3B_USHORT bq_flags;       /* BQ27541 Flags */
    OP3B_USHORT bq_cycles;      /* CycleCount */

    OP3B_UCHAR  chgr_valid;
    OP3B_UCHAR  chgr_rt_sts;    /* PPID 0x0210 +0x10 */
    OP3B_UCHAR  chgr_sts;       /* PPID 0x0210 +0x0E */

    OP3B_UCHAR  bat_if_valid;
    OP3B_UCHAR  bat_pres_sts;   /* PPID 0x0212 +0x08 */

    OP3B_UCHAR  misc_valid;
    OP3B_UCHAR  misc_rt_sts;    /* PPID 0x0216 +0x10 */
    OP3B_UCHAR  misc_idev_sts;  /* PPID 0x0216 +0x08 */

    OP3B_UCHAR  fg_valid;
    OP3B_UCHAR  fg_soc_raw;     /* PPID 0x0240 +0x09 (0..255) */
} OP3B_RAW_SAMPLE;

/* ---- Synthesized battery state served to BATTC.SYS callbacks ---- */
typedef struct {
    OP3B_ULONG  tag;
    OP3B_UCHAR  source;             /* 0=none, 1=bq27541, 2=pmi_fg_fallback */
    OP3B_UCHAR  stale_bq_polls;
    OP3B_UCHAR  soc_pct;            /* 0..100 */
    OP3B_UCHAR  has_valid_sample;
    OP3B_UCHAR  temp_valid;
    OP3B_UCHAR  ac_online;
    OP3B_UCHAR  notify_armed;
    OP3B_UCHAR  reserved0;

    OP3B_ULONG  design_cap_mwh;
    OP3B_ULONG  full_cap_mwh;
    OP3B_ULONG  rem_cap_mwh;
    OP3B_ULONG  volt_mv;            /* mV or OP3B_BATTERY_UNKNOWN_VOLTAGE */
    OP3B_LONG   rate_mw;            /* signed mW or OP3B_BATTERY_UNKNOWN_RATE */
    OP3B_ULONG  power_state;
    OP3B_ULONG  temp_01k;           /* 0.1 K */
    OP3B_ULONG  cycle_count;

    OP3B_BATTERY_NOTIFY notify;
} OP3B_STATE;

static inline OP3B_ULONG op3b_mah_to_mwh(OP3B_ULONG mah) {
    return (mah * OP3B_NOMINAL_VOLTAGE_MV + 500U) / 1000U;
}

/* Exact Linux qpnp-fg.c get_prop_capacity() monotonic SOC conversion (0..255 -> 0..100) */
static inline OP3B_UCHAR op3b_fg_raw_to_soc(OP3B_UCHAR raw) {
    if (raw == 0U) return 0U;
    if (raw == 255U) return 100U;
    return (OP3B_UCHAR)((((OP3B_ULONG)(raw - 1U) * 98U + 126U) / 253U) + 1U);
}

static inline void op3b_state_init(OP3B_STATE *st) {
    OP3B_UCHAR *p = (OP3B_UCHAR *)st;
    for (OP3B_ULONG i = 0U; i < sizeof(*st); ++i) p[i] = 0U;
    st->tag            = OP3B_BATTERY_TAG_DEFAULT;
    st->design_cap_mwh = OP3B_DESIGN_CAPACITY_MWH;
    st->full_cap_mwh   = OP3B_DESIGN_CAPACITY_MWH;
    st->rem_cap_mwh    = OP3B_BATTERY_UNKNOWN_CAPACITY;
    st->volt_mv        = OP3B_BATTERY_UNKNOWN_VOLTAGE;
    st->rate_mw        = OP3B_BATTERY_UNKNOWN_RATE;
    st->power_state    = OP3B_BATTERY_DISCHARGING;
}

/* Validate raw BQ27541 sample; reject obviously corrupted/out-of-range I2C frames. */
static inline OP3B_BOOLEAN op3b_bq_sample_sane(const OP3B_RAW_SAMPLE *raw) {
    if (!raw || !raw->bq_valid) return 0U;
    if (raw->bq_soc > 100U) return 0U;
    if (raw->bq_volt_mv < OP3B_MIN_VALID_VOLT_MV || raw->bq_volt_mv > OP3B_MAX_VALID_VOLT_MV) {
        return 0U;
    }
    return 1U;
}

/* Check whether updated state crosses the armed BATTERY_NOTIFY thresholds or SOC changed. */
static inline OP3B_BOOLEAN op3b_should_notify(
    const OP3B_STATE *st,
    OP3B_ULONG prev_power_state,
    OP3B_UCHAR prev_soc,
    OP3B_UCHAR prev_valid)
{
    if (!st->has_valid_sample) return 0U;
    if (!prev_valid) return 1U;
    if (st->power_state != prev_power_state) return 1U;
    if (st->soc_pct != prev_soc) return 1U;
    if (st->notify_armed) {
        if (st->power_state != st->notify.PowerState) return 1U;
        if (st->rem_cap_mwh != OP3B_BATTERY_UNKNOWN_CAPACITY) {
            if (st->rem_cap_mwh < st->notify.LowCapacity ||
                st->rem_cap_mwh > st->notify.HighCapacity) {
                return 1U;
            }
        }
    }
    return 0U;
}

/* Pure deterministic state update from one hardware poll. Returns 1 if BATTC should be notified. */
static inline OP3B_BOOLEAN op3b_update_state(OP3B_STATE *st, const OP3B_RAW_SAMPLE *raw) {
    OP3B_ULONG prev_ps    = st->power_state;
    OP3B_UCHAR prev_soc   = st->soc_pct;
    OP3B_UCHAR prev_valid = st->has_valid_sample;

    OP3B_BOOLEAN bq_ok = op3b_bq_sample_sane(raw);
    OP3B_BOOLEAN curr_ok = 0U;
    int32_t curr_ma = 0;

    if (bq_ok) {
        st->stale_bq_polls = 0U;
        st->source = 1U;
        st->has_valid_sample = 1U;
        st->soc_pct = (OP3B_UCHAR)raw->bq_soc;
        st->volt_mv = (OP3B_ULONG)raw->bq_volt_mv;

        /* Design capacity (stock OP3 3000 mAh fallback) */
        OP3B_ULONG dc_mah = (raw->bq_dc_mah >= OP3B_MIN_VALID_MAH && raw->bq_dc_mah <= OP3B_MAX_VALID_MAH)
                            ? (OP3B_ULONG)raw->bq_dc_mah : OP3B_DESIGN_CAPACITY_MAH;
        st->design_cap_mwh = op3b_mah_to_mwh(dc_mah);

        /* Full-charge capacity: keep stable/valid within [500, 6000] mAh */
        if (raw->bq_fcc_mah >= OP3B_MIN_VALID_MAH && raw->bq_fcc_mah <= OP3B_MAX_VALID_MAH) {
            st->full_cap_mwh = op3b_mah_to_mwh((OP3B_ULONG)raw->bq_fcc_mah);
        } else if (st->full_cap_mwh == 0U) {
            st->full_cap_mwh = st->design_cap_mwh;
        }

        /* Derive mWh RemainingCapacity directly from TI compensated SOC % so Windows UI
         * matches BQ27541 StateOfCharge(0x2C) to the exact integer percent. */
        if (st->soc_pct == 0U) {
            st->rem_cap_mwh = 0U;
        } else if (st->soc_pct >= 100U) {
            st->rem_cap_mwh = st->full_cap_mwh;
        } else {
            OP3B_ULONG rem = (st->full_cap_mwh * (OP3B_ULONG)st->soc_pct + 50U) / 100U;
            if (rem > st->full_cap_mwh) rem = st->full_cap_mwh;
            st->rem_cap_mwh = rem;
        }

        /* Signed current -> signed power rate in mW */
        curr_ma = (int32_t)raw->bq_curr_ma;
        if (curr_ma >= -OP3B_MAX_ABS_CURR_MA && curr_ma <= OP3B_MAX_ABS_CURR_MA) {
            curr_ok = 1U;
            int32_t mw = (curr_ma * (int32_t)st->volt_mv) / 1000;
            st->rate_mw = (OP3B_LONG)mw;
        } else {
            st->rate_mw = OP3B_BATTERY_UNKNOWN_RATE;
        }

        if (raw->bq_temp_01k >= OP3B_MIN_VALID_TEMP_01K &&
            raw->bq_temp_01k <= OP3B_MAX_VALID_TEMP_01K) {
            st->temp_01k = (OP3B_ULONG)raw->bq_temp_01k;
            st->temp_valid = 1U;
        }

        if (raw->bq_cycles < 0xFFFFU) {
            st->cycle_count = (OP3B_ULONG)raw->bq_cycles;
        }
    } else {
        /* Transient BQ27541 read failure: hold last good BQ sample briefly before FG fallback */
        if (st->source == 1U && st->stale_bq_polls < OP3B_MAX_STALE_BQ_POLLS) {
            st->stale_bq_polls++;
        } else if (raw->fg_valid) {
            st->source = 2U;
            st->has_valid_sample = 1U;
            st->soc_pct = op3b_fg_raw_to_soc(raw->fg_soc_raw);
            if (st->full_cap_mwh == 0U) st->full_cap_mwh = OP3B_DESIGN_CAPACITY_MWH;
            if (st->soc_pct == 0U) {
                st->rem_cap_mwh = 0U;
            } else if (st->soc_pct >= 100U) {
                st->rem_cap_mwh = st->full_cap_mwh;
            } else {
                st->rem_cap_mwh = (st->full_cap_mwh * (OP3B_ULONG)st->soc_pct + 50U) / 100U;
            }
            st->volt_mv = OP3B_BATTERY_UNKNOWN_VOLTAGE;
            st->rate_mw = OP3B_BATTERY_UNKNOWN_RATE;
            st->temp_valid = 0U;
        }
    }

    /* Decode PMI8994 SMBCHG_MISC (0x0216) + SMBCHG_CHGR (0x0210) */
    OP3B_BOOLEAN power_ok    = (raw->misc_valid && ((raw->misc_rt_sts & OP3B_MISC_RT_POWER_OK) != 0U)) ? 1U : 0U;
    OP3B_BOOLEAN chg_full    = (raw->chgr_valid && ((raw->chgr_rt_sts & (OP3B_CHGR_RT_BAT_TCC_REACHED | OP3B_CHGR_RT_CHG_INHIBIT)) != 0U)) ? 1U : 0U;
    OP3B_BOOLEAN chg_holdoff = (raw->chgr_valid && ((raw->chgr_sts & OP3B_CHGR_STS_HOLD_OFF) != 0U)) ? 1U : 0U;
    OP3B_UCHAR   chg_type    = raw->chgr_valid ? (OP3B_UCHAR)((raw->chgr_sts >> OP3B_CHGR_STS_TYPE_SHIFT) & OP3B_CHGR_STS_TYPE_MASK) : 0U;
    OP3B_BOOLEAN chg_active  = (raw->chgr_valid && !chg_full && !chg_holdoff && (chg_type != 0U)) ? 1U : 0U;

    OP3B_BOOLEAN ac_online = 0U;
    if (raw->misc_valid || raw->chgr_valid) {
        ac_online = (power_ok || chg_active || (curr_ok && curr_ma > 10)) ? 1U : 0U;
    } else if (curr_ok && curr_ma > 10) {
        ac_online = 1U;
    }
    st->ac_online = ac_online;

    /* Synthesize Windows BATTERY_STATUS.PowerState */
    OP3B_ULONG ps = 0U;
    if (ac_online) {
        ps |= OP3B_BATTERY_POWER_ON_LINE;
        OP3B_BOOLEAN bq_full = (bq_ok && ((raw->bq_flags & OP3B_BQ_FLAG_FC) != 0U) &&
                                st->soc_pct >= 100U && (!curr_ok || curr_ma <= 10)) ? 1U : 0U;
        if (chg_full || bq_full) {
            /* Plugged in and fully charged: POWER_ON_LINE only */
            if (st->rate_mw == OP3B_BATTERY_UNKNOWN_RATE) {
                st->rate_mw = 0;
            }
        } else if (chg_active || (curr_ok && curr_ma > 10)) {
            ps |= OP3B_BATTERY_CHARGING;
        } else if (curr_ok && curr_ma < -10) {
            /* Plugged in, charger hold-off/idle while system draws from battery */
            ps |= OP3B_BATTERY_DISCHARGING;
        }
    } else {
        ps |= OP3B_BATTERY_DISCHARGING;
        /* Only assert BATTERY_CRITICAL on a fresh verified low-SOC + low-voltage reading
         * so a transient I2C/SPMI glitch can NEVER cause a spurious Windows shutdown. */
        if (st->has_valid_sample && (bq_ok || raw->fg_valid) && st->soc_pct <= OP3B_CRITICAL_SOC_PCT) {
            if (!bq_ok || st->volt_mv < OP3B_CRITICAL_VOLT_MAX_MV) {
                ps |= OP3B_BATTERY_CRITICAL;
            }
        }
    }
    st->power_state = ps;

    return op3b_should_notify(st, prev_ps, prev_soc, prev_valid);
}

/* ---- When to look: a full poll is slow and rare, the cable is one register read and is looked at often. ---- */
#define OP3B_POLL_FAST_MS               1000
#define OP3B_POLL_STEADY_MS             5000
#define OP3B_POLL_DISPOFF_MS            60000
#define OP3B_FAST_POLL_COUNT            3U
#define OP3B_CABLE_LOOK_MS              300
#define OP3B_CABLE_LOOK_DISPOFF_MS      3000   /* on battery with the display off, as often as op3touch.sys wakes up */

typedef struct {
    OP3B_ULONG ticks;       /* full polls since the start or since the cable changed */
    int        left_ms;     /* until the next full poll, 0: count anew */
} OP3B_SCHED;

static inline int op3b_sched_wait(OP3B_SCHED *s, OP3B_BOOLEAN display_on, OP3B_BOOLEAN ac_online) {
    OP3B_BOOLEAN rest = (!display_on && !ac_online) ? 1U : 0U;
    int look = rest ? OP3B_CABLE_LOOK_DISPOFF_MS : OP3B_CABLE_LOOK_MS;
    if (s->left_ms <= 0) {
        s->left_ms = (s->ticks < OP3B_FAST_POLL_COUNT) ? OP3B_POLL_FAST_MS : rest ? OP3B_POLL_DISPOFF_MS : OP3B_POLL_STEADY_MS;
    }
    return s->left_ms < look ? s->left_ms : look;
}

/* The wait is over. Returns 1 if a full poll is due. */
static inline OP3B_BOOLEAN op3b_sched_due(OP3B_SCHED *s, int waited_ms, OP3B_BOOLEAN cable_changed) {
    s->left_ms -= waited_ms;
    if (cable_changed) {
        s->ticks = 0U;      /* the charger needs a moment to settle: a few fast polls follow */
        s->left_ms = 0;
        return 1U;
    }
    if (s->left_ms > 0) return 0U;
    s->ticks++;
    return 1U;
}

static inline OP3B_NTSTATUS op3b_copy_wstr(
    const OP3B_WCHAR *src,
    OP3B_ULONG wchar_count_incl_nul,
    void *buf,
    OP3B_ULONG buf_len,
    OP3B_ULONG *ret_len)
{
    OP3B_ULONG need = wchar_count_incl_nul * (OP3B_ULONG)sizeof(OP3B_WCHAR);
    *ret_len = need;
    if (!buf || buf_len < need) {
        return OP3B_STATUS_BUFFER_TOO_SMALL;
    }
    OP3B_WCHAR *dst = (OP3B_WCHAR *)buf;
    for (OP3B_ULONG i = 0U; i < wchar_count_incl_nul; ++i) {
        dst[i] = src[i];
    }
    return OP3B_STATUS_SUCCESS;
}

static inline OP3B_NTSTATUS op3b_query_tag(const OP3B_STATE *st, OP3B_ULONG *out_tag) {
    if (!out_tag) return OP3B_STATUS_INVALID_DEVICE_REQUEST;
    if (st->tag == OP3B_BATTERY_TAG_INVALID) {
        *out_tag = OP3B_BATTERY_TAG_INVALID;
        return OP3B_STATUS_NO_SUCH_DEVICE;
    }
    *out_tag = st->tag;
    return OP3B_STATUS_SUCCESS;
}

static inline OP3B_NTSTATUS op3b_query_status(
    const OP3B_STATE *st,
    OP3B_ULONG tag,
    OP3B_BATTERY_STATUS *out)
{
    if (!out) return OP3B_STATUS_INVALID_DEVICE_REQUEST;
    if (tag == OP3B_BATTERY_TAG_INVALID || tag != st->tag) {
        return OP3B_STATUS_NO_SUCH_DEVICE;
    }
    out->PowerState = st->power_state;
    out->Capacity   = st->rem_cap_mwh;
    out->Voltage    = st->volt_mv;
    out->Rate       = st->rate_mw;
    return OP3B_STATUS_SUCCESS;
}

static inline OP3B_NTSTATUS op3b_query_information(
    const OP3B_STATE *st,
    OP3B_ULONG tag,
    OP3B_QUERY_INFO_LEVEL level,
    OP3B_LONG at_rate,
    void *buf,
    OP3B_ULONG buf_len,
    OP3B_ULONG *ret_len)
{
    static const OP3B_WCHAR k_dev_name[] = {
        'O','n','e','P','l','u','s',' ','3',' ','B','a','t','t','e','r','y',0
    };
    static const OP3B_WCHAR k_mfg_name[] = {
        'O','n','e','P','l','u','s',' ','/',' ','T','I',' ','B','Q','2','7','5','4','1',0
    };
    static const OP3B_WCHAR k_unique_id[] = {
        'O','P','3','-','B','Q','2','7','5','4','1','-','0','0','0','1',0
    };
    static const OP3B_WCHAR k_serial[] = {
        'O','P','3','B','A','T','T','0','0','0','1',0
    };

    if (!ret_len) return OP3B_STATUS_INVALID_DEVICE_REQUEST;
    *ret_len = 0U;
    if (tag == OP3B_BATTERY_TAG_INVALID || tag != st->tag) {
        return OP3B_STATUS_NO_SUCH_DEVICE;
    }

    switch (level) {
    case Op3BatteryInformation: {
        *ret_len = (OP3B_ULONG)sizeof(OP3B_BATTERY_INFORMATION);
        if (!buf || buf_len < sizeof(OP3B_BATTERY_INFORMATION)) {
            return OP3B_STATUS_BUFFER_TOO_SMALL;
        }
        OP3B_BATTERY_INFORMATION *info = (OP3B_BATTERY_INFORMATION *)buf;
        OP3B_ULONG design = st->design_cap_mwh ? st->design_cap_mwh : OP3B_DESIGN_CAPACITY_MWH;
        OP3B_ULONG full   = st->full_cap_mwh   ? st->full_cap_mwh   : design;
        info->Capabilities        = OP3B_BATTERY_SYSTEM_BATTERY;
        info->Technology          = 1U;
        info->Reserved[0]         = 0U;
        info->Reserved[1]         = 0U;
        info->Reserved[2]         = 0U;
        info->Chemistry[0]        = 'L';
        info->Chemistry[1]        = 'I';
        info->Chemistry[2]        = 'O';
        info->Chemistry[3]        = 'N';
        info->DesignedCapacity    = design;
        info->FullChargedCapacity = full;
        info->DefaultAlert1       = full / 20U; /* 5% critical alert */
        info->DefaultAlert2       = full / 10U; /* 10% low alert */
        info->CriticalBias        = 0U;
        info->CycleCount          = st->cycle_count;
        return OP3B_STATUS_SUCCESS;
    }

    case Op3BatteryGranularityInformation: {
        *ret_len = (OP3B_ULONG)sizeof(OP3B_BATTERY_REPORTING_SCALE);
        if (!buf || buf_len < sizeof(OP3B_BATTERY_REPORTING_SCALE)) {
            return OP3B_STATUS_BUFFER_TOO_SMALL;
        }
        OP3B_BATTERY_REPORTING_SCALE *sc = (OP3B_BATTERY_REPORTING_SCALE *)buf;
        OP3B_ULONG full = st->full_cap_mwh ? st->full_cap_mwh : OP3B_DESIGN_CAPACITY_MWH;
        sc->Granularity = (full + 99U) / 100U;
        sc->Capacity    = full;
        return OP3B_STATUS_SUCCESS;
    }

    case Op3BatteryTemperature: {
        if (!st->temp_valid) {
            return OP3B_STATUS_INVALID_DEVICE_REQUEST;
        }
        *ret_len = (OP3B_ULONG)sizeof(OP3B_ULONG);
        if (!buf || buf_len < sizeof(OP3B_ULONG)) {
            return OP3B_STATUS_BUFFER_TOO_SMALL;
        }
        *(OP3B_ULONG *)buf = st->temp_01k;
        return OP3B_STATUS_SUCCESS;
    }

    case Op3BatteryEstimatedTime: {
        *ret_len = (OP3B_ULONG)sizeof(OP3B_ULONG);
        if (!buf || buf_len < sizeof(OP3B_ULONG)) {
            return OP3B_STATUS_BUFFER_TOO_SMALL;
        }
        OP3B_LONG eff_rate = (at_rate != 0) ? at_rate : st->rate_mw;
        OP3B_ULONG est = OP3B_BATTERY_UNKNOWN_TIME;
        if (st->rem_cap_mwh != OP3B_BATTERY_UNKNOWN_CAPACITY &&
            eff_rate != OP3B_BATTERY_UNKNOWN_RATE &&
            eff_rate < 0 &&
            (at_rate < 0 || (st->power_state & OP3B_BATTERY_DISCHARGING) != 0U)) {
            OP3B_ULONG draw_mw = (OP3B_ULONG)(-eff_rate);
            if (draw_mw > 0U) {
                /* All values <= 23100 * 3600 = 83,160,000 -> pure 32-bit udiv, zero libcalls */
                OP3B_ULONG rem_clamped = (st->rem_cap_mwh > 100000U) ? 100000U : st->rem_cap_mwh;
                est = (rem_clamped * 3600U) / draw_mw;
                if (est > 360000U) est = 360000U;
            }
        }
        *(OP3B_ULONG *)buf = est;
        return OP3B_STATUS_SUCCESS;
    }

    case Op3BatteryDeviceName:
        return op3b_copy_wstr(k_dev_name, (OP3B_ULONG)(sizeof(k_dev_name) / sizeof(k_dev_name[0])), buf, buf_len, ret_len);

    case Op3BatteryManufactureDate: {
        *ret_len = (OP3B_ULONG)sizeof(OP3B_BATTERY_MANUFACTURE_DATE);
        if (!buf || buf_len < sizeof(OP3B_BATTERY_MANUFACTURE_DATE)) {
            return OP3B_STATUS_BUFFER_TOO_SMALL;
        }
        OP3B_BATTERY_MANUFACTURE_DATE *dt = (OP3B_BATTERY_MANUFACTURE_DATE *)buf;
        dt->Day   = 1U;
        dt->Month = 6U;
        dt->Year  = 2016U;
        return OP3B_STATUS_SUCCESS;
    }

    case Op3BatteryManufactureName:
        return op3b_copy_wstr(k_mfg_name, (OP3B_ULONG)(sizeof(k_mfg_name) / sizeof(k_mfg_name[0])), buf, buf_len, ret_len);

    case Op3BatteryUniqueID:
        return op3b_copy_wstr(k_unique_id, (OP3B_ULONG)(sizeof(k_unique_id) / sizeof(k_unique_id[0])), buf, buf_len, ret_len);

    case Op3BatterySerialNumber:
        return op3b_copy_wstr(k_serial, (OP3B_ULONG)(sizeof(k_serial) / sizeof(k_serial[0])), buf, buf_len, ret_len);

    default:
        return OP3B_STATUS_INVALID_DEVICE_REQUEST;
    }
}

/* ---- Retail W10M 10.0.14393.953 HWN0 RGB LED ABI (binary-verified in mshwnclx.sys,
 *      qchwnled8996.sys, and qcbattmngr8996.sys) ----
 *
 *  - mshwnclx!0x100035a0 / 0x10004bc4 & qcbattmngr8996!0x41b8c8:
 *      IOCTL_HWN_SET_STATE = 0x00228000 (CTL_CODE(0x22, 0x000, METHOD_BUFFERED, FILE_WRITE_ACCESS))
 *      IOCTL_HWN_GET_STATE = 0x0022C004 (CTL_CODE(0x22, 0x001, METHOD_BUFFERED, FILE_READ|WRITE_ACCESS))
 *  - qchwnled8996!0x402646 / 0x403248 / 0x40327c & qcbattmngr8996!0x41b876..0x41b8ae:
 *      sizeof(HWN_SETTINGS) == 0x24:
 *        +0x00 HwNId (0=Blue, 1=Green, 2=Red)
 *        +0x04 HwNType (1=HWN_LED)
 *        +0x08 HwNSettings[0] = HwNIntensity (0..100)
 *        +0x0C HwNSettings[1] = HwNPeriod (ms)
 *        +0x10 HwNSettings[2] = HwNDutyCycle (0..100)
 *        +0x14 HwNSettings[3] = HwNCycleCount
 *        +0x18 HwNSettings[4] = HwNGranularity
 *        +0x1C HwNReserved
 *        +0x20 OffOnBlink (0=HWN_OFF, 1=HWN_ON, 2=HWN_BLINK)
 */
#define OP3B_IOCTL_HWN_SET_STATE        0x00228000U
#define OP3B_IOCTL_HWN_GET_STATE        0x0022C004U
#define OP3B_HWN_PAYLOAD_VERSION        1U
#define OP3B_HWN_TYPE_LED               1U

#define OP3B_HWN_LED_BLUE               0U
#define OP3B_HWN_LED_GREEN              1U
#define OP3B_HWN_LED_RED                2U

#define OP3B_HWN_OFF                    0U
#define OP3B_HWN_ON                     1U
#define OP3B_HWN_BLINK                  2U

#define OP3B_LED_INTENSITY_ON           50U
#define OP3B_LED_FULL_SOC_PCT           98U
#define OP3B_HWN_CYCLE_COUNT_INF        0x3B9ACA00U /* 1,000,000,000 — exact qcbattmngr8996!0x41b89c */

#define OP3B_LED_MODE_NONE              0U
#define OP3B_LED_MODE_HWN0              1U
#define OP3B_LED_MODE_SPMI              2U

typedef enum {
    Op3LedOff      = 0,  /* Unplugged / no valid sample / unload */
    Op3LedCharging = 1,  /* Plugged in and charging (Red ON) */
    Op3LedFull     = 2   /* Plugged in and full (FC/TCC or SOC >= 98%, Green ON) */
} OP3B_LED_STATE;

#define OP3B_LED_STATE_UNSET            0xFFU

typedef struct {
    OP3B_ULONG HwNId;            /* +0x00 */
    OP3B_ULONG HwNType;          /* +0x04 */
    OP3B_ULONG HwNIntensity;     /* +0x08 */
    OP3B_ULONG HwNPeriod;        /* +0x0C */
    OP3B_ULONG HwNDutyCycle;     /* +0x10 */
    OP3B_ULONG HwNCycleCount;    /* +0x14 */
    OP3B_ULONG HwNGranularity;   /* +0x18 */
    OP3B_ULONG HwNReserved;      /* +0x1C */
    OP3B_ULONG OffOnBlink;       /* +0x20 */
} OP3B_HWN_SETTINGS;

typedef struct {
    OP3B_ULONG        HwNPayloadSize;    /* +0x00 = 0x30 */
    OP3B_ULONG        HwNPayloadVersion; /* +0x04 = 1 */
    OP3B_ULONG        HwNRequests;       /* +0x08 = 1 */
    OP3B_HWN_SETTINGS Settings;          /* +0x0C..+0x2F */
} OP3B_HWN_PACKET_1LED;

_Static_assert(sizeof(OP3B_HWN_SETTINGS) == 0x24U, "HWN_SETTINGS must be 0x24 bytes");
_Static_assert(__builtin_offsetof(OP3B_HWN_SETTINGS, HwNType) == 0x04U, "HwNType at +0x04");
_Static_assert(__builtin_offsetof(OP3B_HWN_SETTINGS, HwNIntensity) == 0x08U, "HwNIntensity at +0x08");
_Static_assert(__builtin_offsetof(OP3B_HWN_SETTINGS, OffOnBlink) == 0x20U, "OffOnBlink at +0x20");
_Static_assert(sizeof(OP3B_HWN_PACKET_1LED) == 0x30U, "HWN_PACKET_1LED must be 0x30 bytes");
_Static_assert(__builtin_offsetof(OP3B_HWN_PACKET_1LED, Settings) == 0x0CU, "Settings at +0x0C");

static inline OP3B_LED_STATE op3b_desired_led_state(const OP3B_STATE *st) {
    if (!st || !st->has_valid_sample || !st->ac_online) {
        return Op3LedOff;
    }
    if ((st->power_state & OP3B_BATTERY_DISCHARGING) != 0U) {
        return Op3LedCharging;
    }
    if (st->soc_pct >= OP3B_LED_FULL_SOC_PCT ||
        (st->power_state & OP3B_BATTERY_CHARGING) == 0U) {
        return Op3LedFull;
    }
    return Op3LedCharging;
}

static inline void op3b_hwn_build_1led(
    OP3B_HWN_PACKET_1LED *pkt,
    OP3B_ULONG led_id,
    OP3B_BOOLEAN on,
    OP3B_ULONG intensity)
{
    pkt->HwNPayloadSize          = (OP3B_ULONG)sizeof(OP3B_HWN_PACKET_1LED);
    pkt->HwNPayloadVersion       = OP3B_HWN_PAYLOAD_VERSION;
    pkt->HwNRequests             = 1U;
    pkt->Settings.HwNId          = led_id;
    pkt->Settings.HwNType        = OP3B_HWN_TYPE_LED;
    pkt->Settings.HwNIntensity   = on ? intensity : 0U;
    pkt->Settings.HwNPeriod      = 1000U;
    pkt->Settings.HwNDutyCycle   = 50U;
    pkt->Settings.HwNCycleCount  = OP3B_HWN_CYCLE_COUNT_INF;
    pkt->Settings.HwNGranularity = 0U;
    pkt->Settings.HwNReserved    = 0U;
    pkt->Settings.OffOnBlink     = on ? OP3B_HWN_ON : OP3B_HWN_OFF;
}

/* ---- Direct PMI8994 (SID 3) RGB Charging LED Fallback (Tier 2) ----
 * Hardware proof (OP3 live DTB op3_dtb_phandles.txt L7418-7645, dsdt HWN0,
 * Unicorn-emulated retail qcpmic8996.sys 0x42fe40 / 0x41dcf8..0x41eae8, and
 * retail qchwnled8996.sys 0x401c80 / 0x40410c..0x404272):
 *   - PPID 0x03B1 (pwm@b100, LPG ch 0) -> Blue  (RGB_EN_CTL bit 5 = 0x20)
 *   - PPID 0x03B2 (pwm@b200, LPG ch 1) -> Green (RGB_EN_CTL bit 6 = 0x40)
 *   - PPID 0x03B3 (pwm@b300, LPG ch 2) -> Red   (RGB_EN_CTL bit 7 = 0x80)
 *   - PPID 0x03D0 (qcom,leds@d000)     -> RGB_LED current sink & enable controller
 *   - Never alters PMI8994 current-sink limit (stays at OP3 stock 12 mA max).
 */
#define OP3B_PPID_LPG_BLUE              0x03B1U
#define OP3B_PPID_LPG_GREEN             0x03B2U
#define OP3B_PPID_LPG_RED               0x03B3U
#define OP3B_PPID_RGB_LED               0x03D0U

#define OP3B_SPMI_DEV_LPG_BLUE          0U
#define OP3B_SPMI_DEV_LPG_GREEN         1U
#define OP3B_SPMI_DEV_LPG_RED           2U
#define OP3B_SPMI_DEV_RGB_LED           3U

#define OP3B_LPG_REG_PATTERN_CFG        0x40U
#define OP3B_LPG_REG_PWM_SIZE_CLK       0x41U
#define OP3B_LPG_REG_PWM_FREQ           0x42U
#define OP3B_LPG_REG_PWM_TYPE_CFG       0x43U
#define OP3B_LPG_REG_PWM_VALUE_LSB      0x44U
#define OP3B_LPG_REG_PWM_VALUE_MSB      0x45U
#define OP3B_LPG_REG_ENABLE_CTL         0x46U
#define OP3B_LPG_REG_PWM_SYNC           0x47U

#define OP3B_LPG_PATTERN_CFG_MASK       0x1FU
#define OP3B_LPG_PATTERN_CFG_VAL        0x10U /* ramp_direction=1, repeat/toggle/pause=0 */
#define OP3B_LPG_PWM_SIZE_CLK_MASK      0x33U
#define OP3B_LPG_PWM_SIZE_CLK_9B_19M    0x33U /* 9-bit (0x30) | 19.2 MHz clk (0x03) */
#define OP3B_LPG_PWM_FREQ_MASK          0x67U
#define OP3B_LPG_PWM_FREQ_VAL           0x01U /* prediv=/1 (0x00), exp=/2 (0x01) */
#define OP3B_LPG_PWM_TYPE_MASK          0xE0U
#define OP3B_LPG_PWM_TYPE_GLITCH_RM     0x20U /* glitch removal ON */
#define OP3B_LPG_ENABLE_MASK            0xE6U
#define OP3B_LPG_ENABLE_ON              0xC4U /* EN_LPG_OUT(0x80) | EN_PWM_OUT(0x40) | PWM_SRC(0x04) */
#define OP3B_LPG_ENABLE_OFF             0x00U
#define OP3B_LPG_PWM_SYNC_MASK          0x01U
#define OP3B_LPG_PWM_SYNC_TRIG          0x01U
#define OP3B_LPG_PWM9_MAX               0x1FFU

#define OP3B_RGB_REG_SRC_SEL            0x45U
#define OP3B_RGB_REG_EN_CTL             0x46U
#define OP3B_RGB_REG_ATC_CTL            0x47U
#define OP3B_RGB_SRC_SEL_MASK           0x03U
#define OP3B_RGB_SRC_SEL_VPH_PWR        0x01U
#define OP3B_RGB_MASK_BLUE              0x20U
#define OP3B_RGB_MASK_GREEN             0x40U
#define OP3B_RGB_MASK_RED               0x80U

#define OP3B_SPMI_LED_MAX_OPS           32U

typedef struct {
    OP3B_UCHAR dev;   /* OP3B_SPMI_DEV_LPG_{BLUE,GREEN,RED} or OP3B_SPMI_DEV_RGB_LED */
    OP3B_UCHAR reg;   /* 8-bit peripheral register offset */
    OP3B_UCHAR mask;  /* bit mask (0xFF = direct write, else read-modify-write) */
    OP3B_UCHAR val;   /* masked bit value to apply */
} OP3B_SPMI_LED_OP;

_Static_assert(sizeof(OP3B_SPMI_LED_OP) == 4U, "OP3B_SPMI_LED_OP must be 4 bytes");
_Static_assert(OP3B_LPG_ENABLE_ON == 0xC4U, "PMI8994 LPG enable value must be 0xC4");
_Static_assert((OP3B_RGB_MASK_BLUE | OP3B_RGB_MASK_GREEN | OP3B_RGB_MASK_RED) == 0xE0U,
               "RGB channel masks must be bits 5..7");

static inline OP3B_UCHAR op3b_spmi_rgb_mask_for_ch(OP3B_UCHAR ch) {
    if (ch == OP3B_SPMI_DEV_LPG_BLUE)  return OP3B_RGB_MASK_BLUE;
    if (ch == OP3B_SPMI_DEV_LPG_GREEN) return OP3B_RGB_MASK_GREEN;
    if (ch == OP3B_SPMI_DEV_LPG_RED)   return OP3B_RGB_MASK_RED;
    return 0U;
}

/* Convert 0..100% intensity to safe 9-bit PMI8994 LPG PWM value (0..0x1FF). */
static inline OP3B_USHORT op3b_led_intensity_to_pwm9(OP3B_ULONG pct) {
    if (pct == 0U) return 0U;
    if (pct >= 100U) return (OP3B_USHORT)OP3B_LPG_PWM9_MAX;
    OP3B_ULONG v = (pct * OP3B_LPG_PWM9_MAX + 50U) / 100U;
    if (v > OP3B_LPG_PWM9_MAX) v = OP3B_LPG_PWM9_MAX;
    return (OP3B_USHORT)v;
}

/* Validate SPMI PERPH_TYPE bytes read from 0x03B1/0x03B2/0x03B3/0x03D0 before allowing writes. */
static inline OP3B_BOOLEAN op3b_spmi_led_types_valid(
    OP3B_UCHAR lpg_b_type,
    OP3B_UCHAR lpg_g_type,
    OP3B_UCHAR lpg_r_type,
    OP3B_UCHAR rgb_type)
{
    if (lpg_b_type == 0x00U || lpg_b_type == 0xFFU) return 0U;
    if (rgb_type   == 0x00U || rgb_type   == 0xFFU) return 0U;
    if (lpg_g_type != lpg_b_type || lpg_r_type != lpg_b_type) return 0U;
    if (rgb_type   == lpg_b_type) return 0U;
    return 1U;
}

static inline void op3b_spmi_push_op(
    OP3B_SPMI_LED_OP *ops,
    OP3B_ULONG *cnt,
    OP3B_ULONG max_ops,
    OP3B_UCHAR dev,
    OP3B_UCHAR reg,
    OP3B_UCHAR mask,
    OP3B_UCHAR val)
{
    if (*cnt < max_ops) {
        ops[*cnt].dev  = dev;
        ops[*cnt].reg  = reg;
        ops[*cnt].mask = mask;
        ops[*cnt].val  = val;
        (*cnt)++;
    }
}

static inline void op3b_spmi_emit_ch_off(
    OP3B_SPMI_LED_OP *ops,
    OP3B_ULONG *cnt,
    OP3B_ULONG max_ops,
    OP3B_UCHAR ch)
{
    OP3B_UCHAR bit = op3b_spmi_rgb_mask_for_ch(ch);
    op3b_spmi_push_op(ops, cnt, max_ops, OP3B_SPMI_DEV_RGB_LED, OP3B_RGB_REG_EN_CTL,  bit, 0x00U);
    op3b_spmi_push_op(ops, cnt, max_ops, OP3B_SPMI_DEV_RGB_LED, OP3B_RGB_REG_ATC_CTL, bit, 0x00U);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_ENABLE_CTL, OP3B_LPG_ENABLE_MASK, OP3B_LPG_ENABLE_OFF);
}

static inline void op3b_spmi_emit_ch_on(
    OP3B_SPMI_LED_OP *ops,
    OP3B_ULONG *cnt,
    OP3B_ULONG max_ops,
    OP3B_UCHAR ch,
    OP3B_USHORT pwm9)
{
    OP3B_UCHAR bit = op3b_spmi_rgb_mask_for_ch(ch);
    OP3B_UCHAR lsb = (OP3B_UCHAR)(pwm9 & 0xFFU);
    OP3B_UCHAR msb = (OP3B_UCHAR)((pwm9 >> 8) & 0x01U);

    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PATTERN_CFG,  OP3B_LPG_PATTERN_CFG_MASK,   OP3B_LPG_PATTERN_CFG_VAL);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_SIZE_CLK, OP3B_LPG_PWM_SIZE_CLK_MASK,  OP3B_LPG_PWM_SIZE_CLK_9B_19M);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_FREQ,     OP3B_LPG_PWM_FREQ_MASK,      OP3B_LPG_PWM_FREQ_VAL);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_TYPE_CFG, OP3B_LPG_PWM_TYPE_MASK,      OP3B_LPG_PWM_TYPE_GLITCH_RM);
    /* Pre-enable double-write + SYNC latch matching qcpmic8996!0x41e7bc */
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_VALUE_MSB, 0x01U, msb);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_VALUE_LSB, 0xFFU, lsb);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_SYNC,      OP3B_LPG_PWM_SYNC_MASK, OP3B_LPG_PWM_SYNC_TRIG);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_VALUE_MSB, 0x01U, msb);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_VALUE_LSB, 0xFFU, lsb);
    /* Enable LPG PWM output (0xC4) then re-latch value matching qchwnled!0x401e06..0x401e3e */
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_ENABLE_CTL,    OP3B_LPG_ENABLE_MASK, OP3B_LPG_ENABLE_ON);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_VALUE_MSB, 0x01U, msb);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_VALUE_LSB, 0xFFU, lsb);
    op3b_spmi_push_op(ops, cnt, max_ops, ch, OP3B_LPG_REG_PWM_SYNC,      OP3B_LPG_PWM_SYNC_MASK, OP3B_LPG_PWM_SYNC_TRIG);
    /* Enable PMI8994 RGB_LED current sink on VPH_PWR matching qchwnled!0x40414a..0x404246 */
    op3b_spmi_push_op(ops, cnt, max_ops, OP3B_SPMI_DEV_RGB_LED, OP3B_RGB_REG_SRC_SEL, OP3B_RGB_SRC_SEL_MASK, OP3B_RGB_SRC_SEL_VPH_PWR);
    op3b_spmi_push_op(ops, cnt, max_ops, OP3B_SPMI_DEV_RGB_LED, OP3B_RGB_REG_ATC_CTL, bit, 0x00U);
    op3b_spmi_push_op(ops, cnt, max_ops, OP3B_SPMI_DEV_RGB_LED, OP3B_RGB_REG_EN_CTL,  bit, bit);
}

/* Build deterministic PMI8994 register write plan (inactive channels OFF before active ON). */
static inline OP3B_ULONG op3b_spmi_build_led_ops(
    OP3B_LED_STATE target,
    OP3B_ULONG intensity_pct,
    OP3B_SPMI_LED_OP *ops,
    OP3B_ULONG max_ops)
{
    OP3B_ULONG cnt = 0U;
    if (!ops || max_ops == 0U) return 0U;

    OP3B_USHORT pwm9 = op3b_led_intensity_to_pwm9(intensity_pct);
    if (target == Op3LedOff || pwm9 == 0U) {
        op3b_spmi_emit_ch_off(ops, &cnt, max_ops, OP3B_SPMI_DEV_LPG_BLUE);
        op3b_spmi_emit_ch_off(ops, &cnt, max_ops, OP3B_SPMI_DEV_LPG_GREEN);
        op3b_spmi_emit_ch_off(ops, &cnt, max_ops, OP3B_SPMI_DEV_LPG_RED);
    } else if (target == Op3LedCharging) {
        op3b_spmi_emit_ch_off(ops, &cnt, max_ops, OP3B_SPMI_DEV_LPG_BLUE);
        op3b_spmi_emit_ch_off(ops, &cnt, max_ops, OP3B_SPMI_DEV_LPG_GREEN);
        op3b_spmi_emit_ch_on(ops,  &cnt, max_ops, OP3B_SPMI_DEV_LPG_RED, pwm9);
    } else { /* Op3LedFull */
        op3b_spmi_emit_ch_off(ops, &cnt, max_ops, OP3B_SPMI_DEV_LPG_BLUE);
        op3b_spmi_emit_ch_off(ops, &cnt, max_ops, OP3B_SPMI_DEV_LPG_RED);
        op3b_spmi_emit_ch_on(ops,  &cnt, max_ops, OP3B_SPMI_DEV_LPG_GREEN, pwm9);
    }
    return cnt;
}

#endif /* OP3BATT_LOGIC_H */
