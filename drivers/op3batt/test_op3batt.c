/*
 * test_op3batt.c — Exhaustive host unit tests for op3batt_logic.h
 * (compiled against the exact same header embedded in ARM32 op3batt.sys).
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "op3batt_logic.h"

static int g_passed = 0;

#define RUN_TEST(fn) do { fn(); g_passed++; printf("  [PASS] %s\n", #fn); } while (0)

static void test_struct_abis(void) {
    assert(sizeof(OP3B_BATTERY_INFORMATION) == 0x24U);
    assert(sizeof(OP3B_BATTERY_REPORTING_SCALE) == 0x08U);
    assert(sizeof(OP3B_BATTERY_MANUFACTURE_DATE) == 0x04U);
    assert(sizeof(OP3B_BATTERY_STATUS) == 0x10U);
    assert(sizeof(OP3B_BATTERY_NOTIFY) == 0x0CU);
    assert(OP3B_DESIGN_CAPACITY_MWH == 11550U);
}

static void test_fg_raw_conversion(void) {
    assert(op3b_fg_raw_to_soc(0U) == 0U);
    assert(op3b_fg_raw_to_soc(1U) == 1U);
    assert(op3b_fg_raw_to_soc(128U) == 50U);
    assert(op3b_fg_raw_to_soc(254U) == 99U);
    assert(op3b_fg_raw_to_soc(255U) == 100U);
}

static void test_normal_discharge_bq27541(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 1U;
    raw.bq_soc      = 72U;
    raw.bq_volt_mv  = 3920U;
    raw.bq_curr_ma  = -450;
    raw.bq_temp_01k = 3015U; /* 28.35 C */
    raw.bq_rm_mah   = 2088U;
    raw.bq_fcc_mah  = 2900U;
    raw.bq_dc_mah   = 3000U;
    raw.bq_flags    = OP3B_BQ_FLAG_DSG;
    raw.bq_cycles   = 42U;
    raw.chgr_valid  = 1U;
    raw.chgr_rt_sts = 0x00U;
    raw.chgr_sts    = 0x00U;
    raw.misc_valid  = 1U;
    raw.misc_rt_sts = 0x00U; /* POWER_OK = 0 (unplugged) */

    OP3B_BOOLEAN notify = op3b_update_state(&st, &raw);
    assert(notify == 1U);
    assert(st.source == 1U);
    assert(st.soc_pct == 72U);
    assert(st.power_state == OP3B_BATTERY_DISCHARGING);
    assert(st.ac_online == 0U);
    assert(st.design_cap_mwh == 11550U);
    assert(st.full_cap_mwh == 11165U); /* 2900 * 3850 / 1000 */
    assert(st.rem_cap_mwh == 8039U);   /* (11165 * 72 + 50) / 100 */
    assert(st.volt_mv == 3920U);
    assert(st.rate_mw == -1764);       /* -450 * 3920 / 1000 */
    assert(st.temp_valid == 1U && st.temp_01k == 3015U);
    assert(st.cycle_count == 42U);

    /* Identical second poll must NOT re-trigger notification */
    assert(op3b_update_state(&st, &raw) == 0U);

    /* QueryStatus matches */
    OP3B_BATTERY_STATUS bs;
    assert(op3b_query_status(&st, 1U, &bs) == OP3B_STATUS_SUCCESS);
    assert(bs.PowerState == OP3B_BATTERY_DISCHARGING);
    assert(bs.Capacity == 8039U);
    assert(bs.Voltage == 3920U);
    assert(bs.Rate == -1764);

    /* QueryInformation BatteryEstimatedTime: 8039 * 3600 / 1764 = 16406 s */
    OP3B_ULONG est = 0U, rlen = 0U;
    assert(op3b_query_information(&st, 1U, Op3BatteryEstimatedTime, 0, &est, sizeof(est), &rlen) == OP3B_STATUS_SUCCESS);
    assert(rlen == 4U && est == (8039U * 3600U) / 1764U);
}

static void test_usb_charging_fast_and_taper(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 1U;
    raw.bq_soc      = 65U;
    raw.bq_volt_mv  = 4100U;
    raw.bq_curr_ma  = +480; /* 5V USB SDP charging */
    raw.bq_temp_01k = 3050U;
    raw.bq_fcc_mah  = 2950U;
    raw.bq_dc_mah   = 3000U;
    raw.chgr_valid  = 1U;
    raw.chgr_rt_sts = 0x00U;
    raw.chgr_sts    = (2U << OP3B_CHGR_STS_TYPE_SHIFT); /* FAST_CHG */
    raw.misc_valid  = 1U;
    raw.misc_rt_sts = OP3B_MISC_RT_POWER_OK;

    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.ac_online == 1U);
    assert(st.power_state == (OP3B_BATTERY_POWER_ON_LINE | OP3B_BATTERY_CHARGING));
    assert(st.rate_mw == +1968);

    /* Charging -> EstimatedTime must return BATTERY_UNKNOWN_TIME when AtRate==0 */
    OP3B_ULONG est = 0U, rlen = 0U;
    assert(op3b_query_information(&st, 1U, Op3BatteryEstimatedTime, 0, &est, sizeof(est), &rlen) == OP3B_STATUS_SUCCESS);
    assert(est == OP3B_BATTERY_UNKNOWN_TIME);

    /* Explicit negative AtRate overrides for discharge estimate */
    assert(op3b_query_information(&st, 1U, Op3BatteryEstimatedTime, -2000, &est, sizeof(est), &rlen) == OP3B_STATUS_SUCCESS);
    assert(est == (st.rem_cap_mwh * 3600U) / 2000U);

    /* Transition to TAPER_CHG (3) stays POWER_ON_LINE | CHARGING */
    raw.chgr_sts = (3U << OP3B_CHGR_STS_TYPE_SHIFT);
    raw.bq_curr_ma = +180;
    (void)op3b_update_state(&st, &raw);
    assert(st.power_state == (OP3B_BATTERY_POWER_ON_LINE | OP3B_BATTERY_CHARGING));
}

static void test_plugged_in_full_100pct(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 1U;
    raw.bq_soc      = 100U;
    raw.bq_volt_mv  = 4340U;
    raw.bq_curr_ma  = 0;
    raw.bq_fcc_mah  = 2950U;
    raw.bq_flags    = OP3B_BQ_FLAG_FC;
    raw.chgr_valid  = 1U;
    raw.chgr_rt_sts = OP3B_CHGR_RT_BAT_TCC_REACHED;
    raw.chgr_sts    = 0x00U;
    raw.misc_valid  = 1U;
    raw.misc_rt_sts = OP3B_MISC_RT_POWER_OK;

    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.ac_online == 1U);
    /* Must be POWER_ON_LINE ONLY (NOT discharging, NOT charging) */
    assert(st.power_state == OP3B_BATTERY_POWER_ON_LINE);
    assert(st.rem_cap_mwh == st.full_cap_mwh);
    assert(st.rate_mw == 0);

    /* Also test CHG_INHIBIT full condition */
    raw.chgr_rt_sts = OP3B_CHGR_RT_CHG_INHIBIT;
    raw.bq_flags    = 0U;
    (void)op3b_update_state(&st, &raw);
    assert(st.power_state == OP3B_BATTERY_POWER_ON_LINE);
}

static void test_plugged_in_holdoff_not_charging(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 1U;
    raw.bq_soc      = 80U;
    raw.bq_volt_mv  = 4080U;
    raw.bq_curr_ma  = 0;
    raw.bq_fcc_mah  = 3000U;
    raw.chgr_valid  = 1U;
    raw.chgr_sts    = OP3B_CHGR_STS_HOLD_OFF | (2U << OP3B_CHGR_STS_TYPE_SHIFT);
    raw.misc_valid  = 1U;
    raw.misc_rt_sts = OP3B_MISC_RT_POWER_OK;

    (void)op3b_update_state(&st, &raw);
    assert(st.power_state == OP3B_BATTERY_POWER_ON_LINE);

    /* If heavy load exceeds USB input while in hold-off (curr < -10 mA) */
    raw.bq_curr_ma = -200;
    (void)op3b_update_state(&st, &raw);
    assert(st.power_state == (OP3B_BATTERY_POWER_ON_LINE | OP3B_BATTERY_DISCHARGING));
}

static void test_plug_unplug_notification_edges(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 1U;
    raw.bq_soc      = 55U;
    raw.bq_volt_mv  = 3860U;
    raw.bq_curr_ma  = -300;
    raw.bq_fcc_mah  = 3000U;
    raw.misc_valid  = 1U;
    raw.misc_rt_sts = 0x00U;
    raw.chgr_valid  = 1U;
    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.power_state == OP3B_BATTERY_DISCHARGING);

    /* Plug in USB -> must notify immediately */
    raw.misc_rt_sts = OP3B_MISC_RT_POWER_OK;
    raw.chgr_sts    = (2U << OP3B_CHGR_STS_TYPE_SHIFT);
    raw.bq_curr_ma  = +450;
    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.power_state == (OP3B_BATTERY_POWER_ON_LINE | OP3B_BATTERY_CHARGING));

    /* Unplug USB -> must notify immediately */
    raw.misc_rt_sts = 0x00U;
    raw.chgr_sts    = 0x00U;
    raw.bq_curr_ma  = -350;
    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.power_state == OP3B_BATTERY_DISCHARGING);
}

static void test_critical_safety_guards(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    /* Bogus 0% read with 3900 mV (e.g. gauge recalibrating) MUST NOT set CRITICAL! */
    raw.bq_valid    = 1U;
    raw.bq_soc      = 2U;
    raw.bq_volt_mv  = 3900U;
    raw.bq_curr_ma  = -200;
    raw.bq_fcc_mah  = 3000U;
    raw.misc_valid  = 1U;
    (void)op3b_update_state(&st, &raw);
    assert((st.power_state & OP3B_BATTERY_CRITICAL) == 0U);

    /* Real critical: SOC <= 3% AND voltage < 3450 mV AND unplugged -> sets CRITICAL */
    raw.bq_volt_mv = 3350U;
    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.power_state == (OP3B_BATTERY_DISCHARGING | OP3B_BATTERY_CRITICAL));

    /* Plugging in charger immediately clears CRITICAL */
    raw.misc_rt_sts = OP3B_MISC_RT_POWER_OK;
    raw.chgr_valid  = 1U;
    raw.chgr_sts    = (1U << OP3B_CHGR_STS_TYPE_SHIFT); /* PRE_CHG */
    raw.bq_curr_ma  = +150;
    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.power_state == (OP3B_BATTERY_POWER_ON_LINE | OP3B_BATTERY_CHARGING));
}

static void test_transient_i2c_error_and_fg_fallback(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE good;
    memset(&good, 0, sizeof(good));
    good.bq_valid   = 1U;
    good.bq_soc     = 61U;
    good.bq_volt_mv = 3900U;
    good.bq_curr_ma = -400;
    good.bq_fcc_mah = 2900U;
    good.fg_valid   = 1U;
    good.fg_soc_raw = 155U; /* ~60% */
    (void)op3b_update_state(&st, &good);
    assert(st.source == 1U && st.soc_pct == 61U);

    /* Bad BQ reads (out-of-range SOC=0xFFFF or NACK) hold last good BQ for 3 polls */
    OP3B_RAW_SAMPLE bad;
    memset(&bad, 0, sizeof(bad));
    bad.bq_valid   = 1U;
    bad.bq_soc     = 0xFFFFU;
    bad.bq_volt_mv = 0xFFFFU;
    bad.fg_valid   = 1U;
    bad.fg_soc_raw = 150U; /* ((149*98 + 126)/253) + 1 = 59% */

    for (int i = 0; i < 3; ++i) {
        (void)op3b_update_state(&st, &bad);
        assert(st.source == 1U);
        assert(st.soc_pct == 61U);
        assert((st.power_state & OP3B_BATTERY_CRITICAL) == 0U);
    }

    /* 4th consecutive failure falls back seamlessly to PMI8994 FG_SOC */
    OP3B_BOOLEAN notify = op3b_update_state(&st, &bad);
    assert(notify == 1U);
    assert(st.source == 2U);
    assert(st.soc_pct == op3b_fg_raw_to_soc(150U));
    assert(st.volt_mv == OP3B_BATTERY_UNKNOWN_VOLTAGE);
    assert(st.rate_mw == OP3B_BATTERY_UNKNOWN_RATE);
    assert(st.temp_valid == 0U);

    /* Recovery back to BQ27541 restores source=1 immediately */
    good.bq_soc = 60U;
    assert(op3b_update_state(&st, &good) == 1U);
    assert(st.source == 1U && st.soc_pct == 60U && st.volt_mv == 3900U);
}

static void test_boot_without_bq_uses_fg_immediately(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 0U;
    raw.fg_valid    = 1U;
    raw.fg_soc_raw  = 200U; /* 78% */
    raw.misc_valid  = 1U;
    raw.misc_rt_sts = OP3B_MISC_RT_POWER_OK;
    raw.chgr_valid  = 1U;
    raw.chgr_sts    = (2U << OP3B_CHGR_STS_TYPE_SHIFT);

    assert(op3b_update_state(&st, &raw) == 1U);
    assert(st.source == 2U);
    assert(st.soc_pct == op3b_fg_raw_to_soc(200U));
    assert(st.power_state == (OP3B_BATTERY_POWER_ON_LINE | OP3B_BATTERY_CHARGING));
}

static void test_query_information_all_levels(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 1U;
    raw.bq_soc      = 84U;
    raw.bq_volt_mv  = 4120U;
    raw.bq_curr_ma  = -500;
    raw.bq_temp_01k = 2995U;
    raw.bq_fcc_mah  = 2920U;
    raw.bq_dc_mah   = 3000U;
    raw.bq_cycles   = 17U;
    (void)op3b_update_state(&st, &raw);

    /* Wrong tag -> STATUS_NO_SUCH_DEVICE */
    OP3B_ULONG rlen = 0U;
    OP3B_BATTERY_INFORMATION bi;
    assert(op3b_query_information(&st, 0U, Op3BatteryInformation, 0, &bi, sizeof(bi), &rlen) == OP3B_STATUS_NO_SUCH_DEVICE);
    assert(op3b_query_information(&st, 99U, Op3BatteryInformation, 0, &bi, sizeof(bi), &rlen) == OP3B_STATUS_NO_SUCH_DEVICE);

    /* Buffer too small -> STATUS_BUFFER_TOO_SMALL + needed size */
    assert(op3b_query_information(&st, 1U, Op3BatteryInformation, 0, &bi, 4U, &rlen) == OP3B_STATUS_BUFFER_TOO_SMALL);
    assert(rlen == sizeof(OP3B_BATTERY_INFORMATION));

    /* Level 0: BatteryInformation */
    assert(op3b_query_information(&st, 1U, Op3BatteryInformation, 0, &bi, sizeof(bi), &rlen) == OP3B_STATUS_SUCCESS);
    assert(rlen == 0x24U);
    assert(bi.Capabilities == OP3B_BATTERY_SYSTEM_BATTERY);
    assert(bi.Technology == 1U);
    assert(memcmp(bi.Chemistry, "LION", 4) == 0);
    assert(bi.DesignedCapacity == 11550U);
    assert(bi.FullChargedCapacity == op3b_mah_to_mwh(2920U));
    assert(bi.DefaultAlert1 == bi.FullChargedCapacity / 20U);
    assert(bi.DefaultAlert2 == bi.FullChargedCapacity / 10U);
    assert(bi.CycleCount == 17U);

    /* Level 1: BatteryGranularityInformation */
    OP3B_BATTERY_REPORTING_SCALE sc;
    assert(op3b_query_information(&st, 1U, Op3BatteryGranularityInformation, 0, &sc, sizeof(sc), &rlen) == OP3B_STATUS_SUCCESS);
    assert(rlen == 8U && sc.Capacity == bi.FullChargedCapacity && sc.Granularity > 0U);

    /* Level 2: BatteryTemperature */
    OP3B_ULONG temp = 0U;
    assert(op3b_query_information(&st, 1U, Op3BatteryTemperature, 0, &temp, sizeof(temp), &rlen) == OP3B_STATUS_SUCCESS);
    assert(rlen == 4U && temp == 2995U);

    /* Level 5: BatteryManufactureDate */
    OP3B_BATTERY_MANUFACTURE_DATE md;
    assert(op3b_query_information(&st, 1U, Op3BatteryManufactureDate, 0, &md, sizeof(md), &rlen) == OP3B_STATUS_SUCCESS);
    assert(rlen == 4U && md.Day == 1U && md.Month == 6U && md.Year == 2016U);

    /* Levels 4, 6, 7, 8: UTF-16LE strings */
    OP3B_WCHAR wbuf[64];
    OP3B_QUERY_INFO_LEVEL str_levels[4] = {
        Op3BatteryDeviceName, Op3BatteryManufactureName, Op3BatteryUniqueID, Op3BatterySerialNumber
    };
    for (int i = 0; i < 4; ++i) {
        assert(op3b_query_information(&st, 1U, str_levels[i], 0, wbuf, 2U, &rlen) == OP3B_STATUS_BUFFER_TOO_SMALL);
        assert(rlen > 2U && (rlen % 2U) == 0U);
        assert(op3b_query_information(&st, 1U, str_levels[i], 0, wbuf, sizeof(wbuf), &rlen) == OP3B_STATUS_SUCCESS);
        assert(wbuf[(rlen / 2U) - 1U] == 0U);
    }

    /* Unknown level -> STATUS_INVALID_DEVICE_REQUEST */
    assert(op3b_query_information(&st, 1U, (OP3B_QUERY_INFO_LEVEL)99, 0, wbuf, sizeof(wbuf), &rlen) == OP3B_STATUS_INVALID_DEVICE_REQUEST);
}

static void test_battery_notify_thresholds(void) {
    OP3B_STATE st;
    op3b_state_init(&st);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid   = 1U;
    raw.bq_soc     = 50U;
    raw.bq_volt_mv = 3850U;
    raw.bq_curr_ma = -400;
    raw.bq_fcc_mah = 3000U;
    (void)op3b_update_state(&st, &raw);
    assert(st.rem_cap_mwh == 5775U);

    /* Arm notify window [5700, 5850], same power state -> no trigger */
    st.notify.PowerState   = OP3B_BATTERY_DISCHARGING;
    st.notify.LowCapacity  = 5700U;
    st.notify.HighCapacity = 5850U;
    st.notify_armed        = 1U;
    assert(op3b_update_state(&st, &raw) == 0U);

    /* Narrow window so current capacity is below LowCapacity -> triggers notify */
    st.notify.LowCapacity = 5800U;
    assert(op3b_update_state(&st, &raw) == 1U);

    /* QueryTag returns tag 1 */
    OP3B_ULONG tag = 0U;
    assert(op3b_query_tag(&st, &tag) == OP3B_STATUS_SUCCESS && tag == 1U);
}

static void test_hwn_led_abi_and_state_machine(void) {
    /* Binary-verified retail mshwnclx.sys / qchwnled8996.sys / qcbattmngr8996.sys ABI */
    assert(OP3B_IOCTL_HWN_SET_STATE == 0x00228000U);
    assert(OP3B_IOCTL_HWN_GET_STATE == 0x0022C004U);
    assert(sizeof(OP3B_HWN_SETTINGS) == 0x24U);
    assert(sizeof(OP3B_HWN_PACKET_1LED) == 0x30U);

    OP3B_HWN_PACKET_1LED pkt;
    op3b_hwn_build_1led(&pkt, OP3B_HWN_LED_RED, 1U, OP3B_LED_INTENSITY_ON);
    assert(pkt.HwNPayloadSize == 0x30U);
    assert(pkt.HwNPayloadVersion == 1U);
    assert(pkt.HwNRequests == 1U);
    assert(pkt.Settings.HwNId == OP3B_HWN_LED_RED);
    assert(pkt.Settings.HwNType == OP3B_HWN_TYPE_LED);
    assert(pkt.Settings.HwNIntensity == OP3B_LED_INTENSITY_ON);
    assert(pkt.Settings.HwNCycleCount == OP3B_HWN_CYCLE_COUNT_INF);
    assert(pkt.Settings.OffOnBlink == OP3B_HWN_ON);

    op3b_hwn_build_1led(&pkt, OP3B_HWN_LED_GREEN, 0U, OP3B_LED_INTENSITY_ON);
    assert(pkt.Settings.HwNId == OP3B_HWN_LED_GREEN);
    assert(pkt.Settings.HwNIntensity == 0U);
    assert(pkt.Settings.HwNCycleCount == OP3B_HWN_CYCLE_COUNT_INF);
    assert(pkt.Settings.OffOnBlink == OP3B_HWN_OFF);

    OP3B_STATE st;
    op3b_state_init(&st);
    /* No valid sample -> OFF */
    assert(op3b_desired_led_state(&st) == Op3LedOff);

    OP3B_RAW_SAMPLE raw;
    memset(&raw, 0, sizeof(raw));
    raw.bq_valid    = 1U;
    raw.bq_soc      = 60U;
    raw.bq_volt_mv  = 3950U;
    raw.bq_curr_ma  = -350;
    raw.bq_fcc_mah  = 2950U;
    raw.misc_valid  = 1U;
    raw.misc_rt_sts = 0x00U;
    raw.chgr_valid  = 1U;
    (void)op3b_update_state(&st, &raw);
    assert(op3b_desired_led_state(&st) == Op3LedOff);

    /* Plugged in, charging at 60% -> Red (Op3LedCharging) */
    raw.misc_rt_sts = OP3B_MISC_RT_POWER_OK;
    raw.chgr_sts    = (2U << OP3B_CHGR_STS_TYPE_SHIFT);
    raw.bq_curr_ma  = +500;
    (void)op3b_update_state(&st, &raw);
    assert(op3b_desired_led_state(&st) == Op3LedCharging);

    /* Plugged in, SOC reaches 98% (even while taper charging) -> Green (Op3LedFull) */
    raw.bq_soc     = 98U;
    raw.bq_volt_mv = 4280U;
    raw.bq_curr_ma = +120;
    (void)op3b_update_state(&st, &raw);
    assert(op3b_desired_led_state(&st) == Op3LedFull);

    /* Plugged in, Run 120 real snapshot (100%, FC=1, BAT_TCC_REACHED=0x80, -17mA) -> Green */
    raw.bq_soc      = 100U;
    raw.bq_volt_mv  = 4297U;
    raw.bq_curr_ma  = -17;
    raw.bq_flags    = OP3B_BQ_FLAG_FC;
    raw.chgr_rt_sts = OP3B_CHGR_RT_BAT_TCC_REACHED;
    raw.chgr_sts    = 0x00U;
    (void)op3b_update_state(&st, &raw);
    assert(st.power_state == OP3B_BATTERY_POWER_ON_LINE);
    assert(op3b_desired_led_state(&st) == Op3LedFull);

    /* Unplug -> OFF */
    raw.misc_rt_sts = 0x00U;
    raw.chgr_rt_sts = 0x00U;
    raw.bq_curr_ma  = -250;
    (void)op3b_update_state(&st, &raw);
    assert(op3b_desired_led_state(&st) == Op3LedOff);
}

static void apply_mock_spmi_ops(
    OP3B_UCHAR regs[4][256],
    const OP3B_SPMI_LED_OP *ops,
    OP3B_ULONG n,
    int check_no_dual_color)
{
    for (OP3B_ULONG i = 0U; i < n; ++i) {
        assert(ops[i].dev <= OP3B_SPMI_DEV_RGB_LED);
        OP3B_UCHAR cur = regs[ops[i].dev][ops[i].reg];
        OP3B_UCHAR next = (ops[i].mask == 0xFFU)
            ? ops[i].val
            : (OP3B_UCHAR)((cur & (OP3B_UCHAR)~ops[i].mask) | (ops[i].val & ops[i].mask));
        regs[ops[i].dev][ops[i].reg] = next;
        if (check_no_dual_color) {
            /* At no intermediate step may more than 1 RGB channel bit be lit simultaneously. */
            OP3B_UCHAR en = regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_EN_CTL] & 0xE0U;
            assert(en == 0x00U || en == OP3B_RGB_MASK_BLUE || en == OP3B_RGB_MASK_GREEN || en == OP3B_RGB_MASK_RED);
        }
    }
}

static void test_spmi_direct_rgb_led_fallback(void) {
    /* 1. 9-bit PWM intensity scaling (clamped <= 0x1FF) */
    assert(op3b_led_intensity_to_pwm9(0U) == 0U);
    assert(op3b_led_intensity_to_pwm9(50U) == 0x0100U); /* 256 */
    assert(op3b_led_intensity_to_pwm9(100U) == 0x01FFU);
    assert(op3b_led_intensity_to_pwm9(250U) == 0x01FFU);

    /* 2. PERPH_TYPE validation guards */
    assert(op3b_spmi_led_types_valid(0x0BU, 0x0BU, 0x0BU, 0x19U) == 1U);
    assert(op3b_spmi_led_types_valid(0x02U, 0x02U, 0x02U, 0x19U) == 1U);
    assert(op3b_spmi_led_types_valid(0x00U, 0x00U, 0x00U, 0x19U) == 0U);
    assert(op3b_spmi_led_types_valid(0xFFU, 0xFFU, 0xFFU, 0x19U) == 0U);
    assert(op3b_spmi_led_types_valid(0x0BU, 0x0BU, 0x0BU, 0x00U) == 0U);
    assert(op3b_spmi_led_types_valid(0x0BU, 0x0BU, 0x0BU, 0xFFU) == 0U);
    assert(op3b_spmi_led_types_valid(0x0BU, 0x0BU, 0x0CU, 0x19U) == 0U);
    assert(op3b_spmi_led_types_valid(0x19U, 0x19U, 0x19U, 0x19U) == 0U);

    /* 3. Simulate full PMI8994 SID 3 register bank across Charging -> Full -> Off */
    OP3B_UCHAR regs[4][256];
    memset(regs, 0, sizeof(regs));
    /* Seed unrelated reserved bits to verify masked RMW preserves them cleanly */
    regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_EN_CTL]  = 0x05U;
    regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_SRC_SEL] = 0xA0U;
    regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_ATC_CTL] = 0xE0U;

    OP3B_SPMI_LED_OP ops[OP3B_SPMI_LED_MAX_OPS];

    /* Charging -> Red ON (PPID 0x03B3 + RGB bit 0x80), Blue/Green OFF */
    OP3B_ULONG n = op3b_spmi_build_led_ops(Op3LedCharging, OP3B_LED_INTENSITY_ON, ops, OP3B_SPMI_LED_MAX_OPS);
    assert(n == 22U);
    apply_mock_spmi_ops(regs, ops, n, 1);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_PATTERN_CFG]  == 0x10U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_PWM_SIZE_CLK] == 0x33U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_PWM_FREQ]     == 0x01U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_PWM_TYPE_CFG] == 0x20U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_PWM_VALUE_LSB]== 0x00U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_PWM_VALUE_MSB]== 0x01U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_ENABLE_CTL]   == 0xC4U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_PWM_SYNC]     == 0x01U);
    assert(regs[OP3B_SPMI_DEV_LPG_BLUE][OP3B_LPG_REG_ENABLE_CTL]  == 0x00U);
    assert(regs[OP3B_SPMI_DEV_LPG_GREEN][OP3B_LPG_REG_ENABLE_CTL] == 0x00U);
    assert(regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_SRC_SEL]      == 0xA1U); /* preserved 0xA0, set 0x01 */
    assert(regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_EN_CTL]       == 0x85U); /* preserved 0x05, set Red 0x80 */
    assert(regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_ATC_CTL]      == 0x00U);

    /* Transition Charging -> Full (Red OFF BEFORE Green ON -> zero dual-color flash!) */
    n = op3b_spmi_build_led_ops(Op3LedFull, OP3B_LED_INTENSITY_ON, ops, OP3B_SPMI_LED_MAX_OPS);
    assert(n == 22U);
    apply_mock_spmi_ops(regs, ops, n, 1);
    assert(regs[OP3B_SPMI_DEV_LPG_GREEN][OP3B_LPG_REG_ENABLE_CTL] == 0xC4U);
    assert(regs[OP3B_SPMI_DEV_LPG_GREEN][OP3B_LPG_REG_PWM_VALUE_MSB] == 0x01U);
    assert(regs[OP3B_SPMI_DEV_LPG_GREEN][OP3B_LPG_REG_PWM_VALUE_LSB] == 0x00U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_ENABLE_CTL]   == 0x00U);
    assert(regs[OP3B_SPMI_DEV_LPG_BLUE][OP3B_LPG_REG_ENABLE_CTL]  == 0x00U);
    assert(regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_EN_CTL]       == 0x45U); /* Green 0x40 + preserved 0x05 */

    /* Transition Full -> Off (all 3 channels OFF cleanly) */
    n = op3b_spmi_build_led_ops(Op3LedOff, OP3B_LED_INTENSITY_ON, ops, OP3B_SPMI_LED_MAX_OPS);
    assert(n == 9U);
    apply_mock_spmi_ops(regs, ops, n, 1);
    assert(regs[OP3B_SPMI_DEV_LPG_BLUE][OP3B_LPG_REG_ENABLE_CTL]  == 0x00U);
    assert(regs[OP3B_SPMI_DEV_LPG_GREEN][OP3B_LPG_REG_ENABLE_CTL] == 0x00U);
    assert(regs[OP3B_SPMI_DEV_LPG_RED][OP3B_LPG_REG_ENABLE_CTL]   == 0x00U);
    assert(regs[OP3B_SPMI_DEV_RGB_LED][OP3B_RGB_REG_EN_CTL]       == 0x05U); /* all 3 RGB bits clear */
}

static int s_wait_total(OP3B_SCHED *s, OP3B_BOOLEAN disp, OP3B_BOOLEAN ac, int *looks) {
    int t = 0;
    *looks = 0;
    for (;;) {
        int w = op3b_sched_wait(s, disp, ac);
        assert(w > 0);
        t += w;
        ++*looks;
        if (op3b_sched_due(s, w, 0U)) return t;
    }
}

static void test_poll_schedule(void) {
    OP3B_SCHED s = { 0U, 0 };
    int looks;
    for (int i = 0; i < 3; ++i) assert(s_wait_total(&s, 1U, 0U, &looks) == 1000 && looks == 4);
    assert(s_wait_total(&s, 1U, 0U, &looks) == 5000 && looks == 17);        /* the full poll stays as rare as before */
    assert(s_wait_total(&s, 0U, 1U, &looks) == 5000);
    assert(s_wait_total(&s, 0U, 0U, &looks) == 60000 && looks == 20);
    assert(op3b_sched_wait(&s, 0U, 0U) == 3000);                            /* cable noticed within 3 s, display off */
    assert(op3b_sched_due(&s, 3000, 1U) == 1U && s.ticks == 0U);
    for (int i = 0; i < 3; ++i) assert(s_wait_total(&s, 1U, 1U, &looks) == 1000);
    assert(s_wait_total(&s, 1U, 1U, &looks) == 5000);
    assert(op3b_sched_wait(&s, 1U, 1U) == 300 && op3b_sched_due(&s, 300, 0U) == 0U);
    s.left_ms = 0;                                                          /* display turned off: the long pause starts anew */
    assert(s_wait_total(&s, 0U, 0U, &looks) == 60000);
}

int main(void) {
    printf("Running op3batt_logic.h host unit tests...\n");
    RUN_TEST(test_struct_abis);
    RUN_TEST(test_fg_raw_conversion);
    RUN_TEST(test_normal_discharge_bq27541);
    RUN_TEST(test_usb_charging_fast_and_taper);
    RUN_TEST(test_plugged_in_full_100pct);
    RUN_TEST(test_plugged_in_holdoff_not_charging);
    RUN_TEST(test_plug_unplug_notification_edges);
    RUN_TEST(test_critical_safety_guards);
    RUN_TEST(test_transient_i2c_error_and_fg_fallback);
    RUN_TEST(test_boot_without_bq_uses_fg_immediately);
    RUN_TEST(test_query_information_all_levels);
    RUN_TEST(test_battery_notify_thresholds);
    RUN_TEST(test_hwn_led_abi_and_state_machine);
    RUN_TEST(test_spmi_direct_rgb_led_fallback);
    RUN_TEST(test_poll_schedule);
    printf("ALL_%d_OP3BATT_UNIT_TESTS_PASSED\n", g_passed);
    return 0;
}
