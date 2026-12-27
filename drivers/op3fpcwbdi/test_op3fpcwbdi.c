/*
 * test_op3fpcwbdi.c — Exhaustive host unit tests for op3fpcwbdi_abi.h (Stage-1 + Stage-2)
 * Compile: gcc -std=c11 -O2 -Wall -Wextra -Werror test_op3fpcwbdi.c -o test_op3fpcwbdi
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "op3fpcwbdi_abi.h"

static int g_pass = 0;
#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static int wstr_eq_ascii(const OP3F_WCHAR *ws, const char *asc) {
    size_t i = 0;
    while (asc[i] != '\0') {
        if (ws[i] != (OP3F_WCHAR)(unsigned char)asc[i]) return 0;
        i++;
    }
    return ws[i] == 0U;
}

static int hex_eq(const OP3F_UCHAR *got, size_t n, const char *hex) {
    for (size_t i = 0; i < n; ++i) {
        unsigned int hi, lo;
        char c0 = hex[i * 2], c1 = hex[i * 2 + 1];
        hi = (c0 >= '0' && c0 <= '9') ? (unsigned int)(c0 - '0') : (unsigned int)(c0 - 'a' + 10);
        lo = (c1 >= '0' && c1 <= '9') ? (unsigned int)(c1 - '0') : (unsigned int)(c1 - 'a' + 10);
        if (got[i] != (OP3F_UCHAR)((hi << 4) | lo)) return 0;
    }
    return 1;
}

/* ---- Suite 1: Struct layouts & _Static_assert parity ---- */
static int test_struct_layouts(void) {
    CHECK(sizeof(OP3F_WINBIO_SENSOR_ATTRIBUTES) == 0x62CU);
    CHECK(sizeof(OP3F_WINBIO_BLANK_PAYLOAD) == 0x08U);
    CHECK(sizeof(OP3F_WINBIO_CALIBRATION_INFO) == 0x10U);
    CHECK(sizeof(OP3F_WINBIO_DIAGNOSTICS) == 0x14U);
    CHECK(sizeof(OP3F_WINBIO_SET_INDICATOR) == 0x0CU);
    CHECK(sizeof(OP3F_WINBIO_SUPPORTED_ALGORITHMS) == 0x10U);
    CHECK(sizeof(OP3F_WINBIO_CAPTURE_PARAMETERS) == 0x20U);
    CHECK(sizeof(OP3F_WINBIO_BIR) == 0x20U);
    CHECK(sizeof(OP3F_WINBIO_CAPTURE_DATA) == 0x44U);
    CHECK(sizeof(OP3F_DB_META_HEADER) == 0x30U);
    CHECK(sizeof(OP3F_TR_EXECUTE_IN) == 0x30U);
    CHECK(sizeof(OP3F_TR_EXECUTE_OUT) == 0x10U);
    CHECK(sizeof(OP3F_TA_PROXY_IN) == 0x48U);
    CHECK(sizeof(OP3F_TA_PROXY_OUT) == 0x88U);
    g_pass++;
    return 0;
}

/* ---- Suite 2: WBDI 2-call size negotiation & payloads ---- */
static int test_wbdi_payloads(void) {
    OP3F_ULONG buf[8];
    OP3F_ULONG ret_len = 99U;
    OP3F_BOOLEAN full = 1U;

    CHECK(op3f_wbdi_size_check(NULL, 16U, 0x62CU, &ret_len, &full) == OP3F_STATUS_BUFFER_TOO_SMALL);
    CHECK(full == 0U && ret_len == 0U);
    CHECK(op3f_wbdi_size_check(buf, 3U, 0x62CU, &ret_len, &full) == OP3F_STATUS_BUFFER_TOO_SMALL);
    CHECK(full == 0U && ret_len == 0U);

    memset(buf, 0xAA, sizeof(buf));
    CHECK(op3f_wbdi_size_check(buf, 4U, 0x62CU, &ret_len, &full) == OP3F_STATUS_SUCCESS);
    CHECK(full == 0U && ret_len == 4U && buf[0] == 0x62CU);

    CHECK(op3f_wbdi_size_check(buf, 0x62CU, 0x62CU, &ret_len, &full) == OP3F_STATUS_SUCCESS);
    CHECK(full == 1U);

    /* Attributes */
    OP3F_PROBE_STATE ps;
    op3f_mem_zero(&ps, (OP3F_ULONG)sizeof(ps));
    ps.ProbeDone = 1U;
    ps.SensorReady = 1U;
    ps.SensorWidth = 56U;
    ps.SensorHeight = 192U;

    OP3F_WINBIO_SENSOR_ATTRIBUTES attr;
    CHECK(op3f_fill_attributes(&ps, &attr, (OP3F_ULONG)sizeof(attr), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(ret_len == 0x62CU && attr.PayloadSize == 0x62CU && attr.WinBioHresult == OP3F_S_OK);
    CHECK(attr.SensorType == OP3F_WINBIO_TYPE_FINGERPRINT);
    CHECK(attr.SensorSubType == OP3F_WINBIO_FP_SENSOR_SUBTYPE_TOUCH);
    CHECK(attr.Capabilities == (OP3F_WINBIO_CAPABILITY_SENSOR | OP3F_WINBIO_CAPABILITY_SECURE));
    CHECK(wstr_eq_ascii(attr.ManufacturerName, "Fingerprint Cards"));
    CHECK(wstr_eq_ascii(attr.ModelName, "OP3 FPC1020 WBDI"));
    CHECK(attr.FirmwareVersion.MajorVersion == 2U && attr.FirmwareVersion.MinorVersion == 56U);
    CHECK(attr.SupportedFormatEntries == 1U);
    CHECK(attr.SupportedFormat[0].Owner == 0x001BU && attr.SupportedFormat[0].Type == 0x0401U);

    /* SensorStatus states */
    OP3F_WINBIO_DIAGNOSTICS diag;
    ps.ProbeDone = 0U;
    CHECK(op3f_fill_sensor_status(&ps, &diag, (OP3F_ULONG)sizeof(diag), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(ret_len == 0x14U && diag.SensorStatus == OP3F_WINBIO_SENSOR_BUSY);
    ps.ProbeDone = 1U; ps.SensorReady = 1U;
    CHECK(op3f_fill_sensor_status(&ps, &diag, (OP3F_ULONG)sizeof(diag), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(diag.SensorStatus == OP3F_WINBIO_SENSOR_READY);
    ps.SensorReady = 0U;
    CHECK(op3f_fill_sensor_status(&ps, &diag, (OP3F_ULONG)sizeof(diag), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(diag.SensorStatus == OP3F_WINBIO_SENSOR_FAILURE);

    /* Reset / Calibrate / Indicator / SupportedAlgs / CaptureData */
    OP3F_WINBIO_BLANK_PAYLOAD rst;
    CHECK(op3f_fill_reset_payload(OP3F_S_OK, &rst, (OP3F_ULONG)sizeof(rst), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(ret_len == 0x08U && rst.WinBioHresult == OP3F_S_OK);

    OP3F_WINBIO_CALIBRATION_INFO cal;
    CHECK(op3f_fill_calibrate_payload(OP3F_WINBIO_E_DEVICE_FAILURE, &cal, (OP3F_ULONG)sizeof(cal), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(ret_len == 0x10U && cal.WinBioHresult == OP3F_WINBIO_E_DEVICE_FAILURE);

    OP3F_WINBIO_SET_INDICATOR ind;
    CHECK(op3f_fill_indicator_payload(OP3F_WINBIO_INDICATOR_OFF, &ind, (OP3F_ULONG)sizeof(ind), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(ret_len == 0x0CU && ind.IndicatorStatus == OP3F_WINBIO_INDICATOR_OFF);

    OP3F_WINBIO_SUPPORTED_ALGORITHMS alg;
    CHECK(op3f_fill_supported_algs(&alg, (OP3F_ULONG)sizeof(alg), &ret_len) == OP3F_STATUS_SUCCESS);
    CHECK(ret_len == 0x10U && alg.NumberOfAlgorithms == 0U && alg.WinBioHresult == OP3F_S_OK);

    OP3F_WINBIO_CAPTURE_DATA cd;
    op3f_fill_capture_data(&cd, OP3F_S_OK, OP3F_WINBIO_SENSOR_ACCEPT, 0U);
    CHECK(cd.PayloadSize == 0x44U && cd.WinBioHresult == OP3F_S_OK && cd.SensorStatus == 1U && cd.RejectDetail == 0U);
    CHECK(cd.CaptureDataSize == 0x2CU && cd.Bir.VendorDataBlock.Size == 0x0CU && cd.Bir.VendorDataBlock.Offset == 0x20U);
    g_pass++;
    return 0;
}

/* ---- Suite 3: OP3 TA sensor info parser + allowlist ---- */
static int test_ta_helpers(void) {
    OP3F_ULONG resp[OP3F_TA_BUF_WORDS];
    op3f_mem_zero(resp, (OP3F_ULONG)sizeof(resp));
    resp[1] = 0x0000C038U; /* width=56, height=192 */
    resp[2] = 0U;
    OP3F_UCHAR w = 0U, h = 0U;
    OP3F_ULONG rc = 0xFFU;
    CHECK(op3f_parse_sensor_info(resp, &w, &h, &rc) == 1U && w == 56U && h == 192U && rc == 0U);
    resp[2] = 5U;
    CHECK(op3f_parse_sensor_info(resp, &w, &h, &rc) == 0U && rc == 5U);

    CHECK(op3f_cmd_allowed_for_proxy(OP3F_TA_CMD_INIT_SENSOR_CFG) == 1U);
    CHECK(op3f_cmd_allowed_for_proxy(OP3F_TA_CMD_GET_HW_AUTH_CHALLENGE) == 1U);
    CHECK(op3f_cmd_allowed_for_proxy(0x02U) == 0U);
    CHECK(op3f_cmd_allowed_for_proxy(0x2DU) == 0U);
    CHECK(op3f_cmd_allowed_for_proxy(0x31U) == 0U);
    CHECK(op3f_decode_straps(1U, 1U) == 3U);
    g_pass++;
    return 0;
}

/* ---- Suite 4: FIPS 180-4 SHA-256 + RFC 4231 HMAC-SHA256 + Zero-Key HAT + WinBio HMAC ---- */
static int test_crypto_vectors(void) {
    OP3F_UCHAR d[32];

    /* SHA-256("") */
    op3f_sha256((const OP3F_UCHAR *)"", 0U, d);
    CHECK(hex_eq(d, 32, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));

    /* SHA-256("abc") */
    op3f_sha256((const OP3F_UCHAR *)"abc", 3U, d);
    CHECK(hex_eq(d, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

    /* SHA-256 multi-block (> 64 bytes) */
    const char *msg2 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    op3f_sha256((const OP3F_UCHAR *)msg2, (OP3F_ULONG)strlen(msg2), d);
    CHECK(hex_eq(d, 32, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));

    /* RFC 4231 Test Case 1: Key = 0x0b * 20, Data = "Hi There" */
    OP3F_UCHAR k1[20];
    memset(k1, 0x0B, sizeof(k1));
    op3f_hmac_sha256(k1, 20U, (const OP3F_UCHAR *)"Hi There", 8U, d);
    CHECK(hex_eq(d, 32, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));

    /* RFC 4231 Test Case 2: Key = "Jefe", Data = "what do ya want for nothing?" */
    op3f_hmac_sha256(
        (const OP3F_UCHAR *)"Jefe", 4U,
        (const OP3F_UCHAR *)"what do ya want for nothing?", 28U, d);
    CHECK(hex_eq(d, 32, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));

    /* RFC 4231 Test Case 6: Key = 0xAA * 131 (> 64 bytes, tests key hashing path) */
    OP3F_UCHAR k6[131];
    memset(k6, 0xAA, sizeof(k6));
    const char *d6 = "Test Using Larger Than Block-Size Key - Hash Key First";
    op3f_hmac_sha256(k6, 131U, (const OP3F_UCHAR *)d6, (OP3F_ULONG)strlen(d6), d);
    CHECK(hex_eq(d, 32, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));

    /* Zero-key HMAC-SHA256 (tz.img CHmac key_len==0 -> 64 zero bytes!) */
    OP3F_UCHAR hat[OP3F_HW_AUTH_TOKEN_LEN];
    op3f_build_hw_auth_token(0x11223344U, 0x55667788U, 1U, 0U, hat);
    CHECK(hat[0] == 0U);
    CHECK(op3f_rd_le32(hat, 1U) == 0x11223344U);
    CHECK(op3f_rd_le32(hat, 5U) == 0x55667788U);
    CHECK(op3f_rd_le32(hat, 9U) == 1U);
    OP3F_UCHAR zkey[64];
    memset(zkey, 0, sizeof(zkey));
    OP3F_UCHAR expect_mac[32];
    op3f_hmac_sha256(zkey, 64U, hat, 0x25U, expect_mac);
    CHECK(memcmp(hat + 0x25U, expect_mac, 32U) == 0);

    /* WinBio PCP_HMAC_AUTH_SIGNATURE cross-check against manual SHA256/HMAC */
    const OP3F_UCHAR wkey[32] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32 };
    const OP3F_UCHAR sid[12]  = { 1,1,0,0,0,0,0,5,18,0,0,0 };
    const OP3F_UCHAR nonce[32]= { 0xA1,0xB2,0xC3,0xD4 };
    OP3F_UCHAR sig1[32], sig2[32], pref[32], ahash[32], tmp[32 + 4 + 32];
    op3f_compute_winbio_auth_hmac(wkey, 32U, sid, 12U, nonce, 32U, sig1);
    op3f_sha256(sid, 12U, pref);
    memcpy(tmp, nonce, 32U);
    tmp[32] = 0xFFU; tmp[33] = 0xFFU; tmp[34] = 0xFFU; tmp[35] = 0xE2U; /* be32(-30) */
    memcpy(tmp + 36, pref, 32U);
    op3f_sha256(tmp, sizeof(tmp), ahash);
    op3f_hmac_sha256(wkey, 32U, ahash, 32U, sig2);
    CHECK(memcmp(sig1, sig2, 32U) == 0);
    g_pass++;
    return 0;
}

/* ============================================================================
 * Mock OP3 QSEE fpctzapp.mbn Engine (faithfully enforces every TZ check!)
 * ============================================================================ */
typedef struct {
    OP3F_ULONG active_set_id;      /* -1 until cmd 0x1E(0) */
    OP3F_ULONG challenge_lo;
    OP3F_ULONG challenge_hi;
    OP3F_UCHAR auth_validated;     /* ctx+0x10c0: checked by cmd 0x05 END_ENROL! */
    OP3F_UCHAR enrol_active;
    OP3F_UCHAR identify_active;
    OP3F_UCHAR pad0;
    OP3F_ULONG enrol_step_idx;
    OP3F_ULONG wake_rearm_count;
    OP3F_ULONG last_begin_identify_mask;

    /* Simulated OP3 ctx->db (5 slots; each slot holds a 2048-byte template payload -> large enough to test chunking if desired) */
    OP3F_UCHAR slot_used[OP3F_MAX_SLOTS];
    OP3F_ULONG slot_rev[OP3F_MAX_SLOTS];

    /* Scripted test behavior for ENROL and IDENTIFY */
    OP3F_ULONG enrol_script_progress[8];
    OP3F_ULONG enrol_script_res[8];
    OP3F_ULONG enrol_script_rem[8];
    OP3F_ULONG next_identify_res;   /* 0=no_match, 1=match, 2=match+updated */
    OP3F_ULONG next_identify_slot;  /* 0..4 */
    OP3F_ULONG db_pad_bytes;        /* extra bytes to force multi-chunk > 0xFFF8 B! */

    /* Allocation tracker (verifies zero memory leaks!) */
    int live_allocs;
} MOCK_OP3_TA;

static OP3F_UCHAR *mock_alloc(void *ctx, OP3F_ULONG sz) {
    MOCK_OP3_TA *ta = (MOCK_OP3_TA *)ctx;
    OP3F_UCHAR *p = (OP3F_UCHAR *)malloc(sz);
    if (p) ta->live_allocs++;
    return p;
}

static void mock_free(void *ctx, OP3F_UCHAR *ptr) {
    MOCK_OP3_TA *ta = (MOCK_OP3_TA *)ctx;
    if (ptr) {
        ta->live_allocs--;
        free(ptr);
    }
}

static OP3F_ULONG mock_ta_db_size(const MOCK_OP3_TA *ta) {
    return 0x40U + ta->db_pad_bytes;
}

static OP3F_NTSTATUS mock_ta_exec(
    void *ctx,
    const OP3F_ULONG req_in[OP3F_TA_BUF_WORDS],
    OP3F_ULONG req_out[OP3F_TA_BUF_WORDS],
    OP3F_ULONG resp_out[OP3F_TA_BUF_WORDS])
{
    MOCK_OP3_TA *ta = (MOCK_OP3_TA *)ctx;
    OP3F_ULONG req[OP3F_TA_BUF_WORDS];
    OP3F_ULONG resp[OP3F_TA_BUF_WORDS];
    memcpy(req, req_in, sizeof(req));
    memset(resp, 0, sizeof(resp));
    resp[0] = req[0];
    resp[1] = 0U;

    switch (req[0]) {
    case OP3F_TA_CMD_INIT_SENSOR_CFG:
        resp[1] = 0U;
        break;
    case OP3F_TA_CMD_SET_ACTIVE_FP_SET:
        ta->active_set_id = req[1];
        resp[1] = 0U;
        break;
    case OP3F_TA_CMD_FINGER_DETECT_INIT:
        ta->wake_rearm_count++;
        resp[1] = 0U;
        break;
    case OP3F_TA_CMD_GET_HW_AUTH_CHALLENGE:
        ta->challenge_lo ^= 0xA5A55A5AU;
        ta->challenge_lo += 0x12345679U;
        ta->challenge_hi = 0xDEADBEEFU;
        req[2] = ta->challenge_lo;
        req[3] = ta->challenge_hi;
        resp[1] = 0U;
        break;
    case OP3F_TA_CMD_BEGIN_ENROL:
        if (ta->active_set_id != 0U) {
            resp[1] = 1U;
        } else {
            ta->enrol_active = 1U;
            ta->enrol_step_idx = 0U;
            resp[1] = 0U;
        }
        break;
    case OP3F_TA_CMD_ENROL:
        /* Real op3_fpctzapp.mbn!0x4546 checks req[1] > 0x23 (sizeof(fpc_enroll_data_t) = 0x24)! */
        if (!ta->enrol_active) {
            resp[11] = 9U;
        } else if (req[1] < OP3F_TA_ENROL_DATA_BYTES) {
            ta->enrol_active = 0U;
            resp[11] = 0x0BU;
        } else {
            OP3F_ULONG k = ta->enrol_step_idx;
            if (k >= 8U) k = 7U;
            resp[1] = ta->enrol_script_progress[k];
            resp[3] = ta->enrol_script_res[k];
            resp[10] = req[1];
            resp[11] = 0U;
            ta->enrol_step_idx++;
        }
        break;
    case OP3F_TA_CMD_GET_REMAINING_TOUCHES: {
        OP3F_ULONG k = (ta->enrol_step_idx > 0U) ? (ta->enrol_step_idx - 1U) : 0U;
        if (k >= 8U) k = 7U;
        resp[1] = ta->enrol_script_rem[k];
        resp[2] = 0U;
        break;
    }
    case OP3F_TA_CMD_END_ENROL:
        ta->enrol_active = 0U;
        if (!ta->auth_validated) {
            /* Mirrors real op3_fpctzapp.mbn!0x46ea: silently discards template if ctx+0x10c0 == 0! */
            resp[1] = 0xFFFFFFFFU;
        } else {
            OP3F_ULONG slot = 0xFFFFFFFFU;
            for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
                if (!ta->slot_used[i]) { slot = i; break; }
            }
            if (slot < OP3F_MAX_SLOTS) {
                ta->slot_used[slot] = 1U;
                ta->slot_rev[slot] = 1U;
                resp[1] = slot; /* 0..4! */
            } else {
                resp[1] = 0xFFFFFFFFU;
            }
        }
        ta->auth_validated = 0U;
        break;
    case OP3F_TA_CMD_GET_INDICES: {
        OP3F_ULONG cnt = 0U;
        for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
            if (ta->slot_used[i]) {
                resp[1U + cnt] = i;
                cnt++;
            }
        }
        resp[6] = cnt;
        resp[7] = 0U;
        break;
    }
    case OP3F_TA_CMD_BEGIN_IDENTIFY: {
        OP3F_ULONG cnt = req[6];
        ta->last_begin_identify_mask = 0U;
        for (OP3F_ULONG i = 0U; i < cnt && i < OP3F_MAX_SLOTS; ++i) {
            if (req[1U + i] < OP3F_MAX_SLOTS) {
                ta->last_begin_identify_mask |= (1U << req[1U + i]);
            }
        }
        ta->identify_active = 1U;
        resp[1] = 0U;
        break;
    }
    case OP3F_TA_CMD_IDENTIFY:
        if (!ta->identify_active) {
            resp[5] = 1U;
        } else {
            OP3F_ULONG sl = ta->next_identify_slot;
            if ((ta->next_identify_res == 1U || ta->next_identify_res == 2U) &&
                sl < OP3F_MAX_SLOTS && ta->slot_used[sl] &&
                (ta->last_begin_identify_mask & (1U << sl)) != 0U) {
                resp[1] = ta->next_identify_res;
                resp[3] = sl;
                if (ta->next_identify_res == 2U) ta->slot_rev[sl]++;
            } else {
                resp[1] = 0U;
                resp[3] = 0U;
            }
            resp[5] = 0U;
        }
        break;
    case OP3F_TA_CMD_END_IDENTIFY:
        ta->identify_active = 0U;
        resp[1] = 0U;
        break;
    case OP3F_TA_CMD_GET_DB_BLOB_SIZE:
        req[1] = mock_ta_db_size(ta);
        resp[1] = 0U;
        break;
    default:
        resp[1] = 0xFEU;
        break;
    }

    if (req_out)  memcpy(req_out, req, sizeof(req));
    if (resp_out) memcpy(resp_out, resp, sizeof(resp));
    return OP3F_STATUS_SUCCESS;
}

static OP3F_NTSTATUS mock_ta_shbuf(
    void *ctx,
    OP3F_ULONG cmd_id,
    OP3F_UCHAR *buf,
    OP3F_ULONG len,
    OP3F_BOOLEAN is_read_from_ta,
    OP3F_ULONG *out_ta_rc)
{
    MOCK_OP3_TA *ta = (MOCK_OP3_TA *)ctx;
    *out_ta_rc = 1U;

    if (cmd_id == OP3F_TA_CMD_VALIDATE_AUTH_CHALLENGE) {
        /* Exact mirror of op3_fpctzapp.mbn!0x5be8 + tz.img CHmac(key_len==0)! */
        if (is_read_from_ta || len != OP3F_HW_AUTH_TOKEN_LEN) return OP3F_STATUS_SUCCESS;
        if (buf[0] != 0U) return OP3F_STATUS_SUCCESS;
        if (op3f_rd_le32(buf, 1U) != ta->challenge_lo ||
            op3f_rd_le32(buf, 5U) != ta->challenge_hi) {
            return OP3F_STATUS_SUCCESS;
        }
        OP3F_UCHAR expected[32];
        op3f_hmac_sha256(0, 0U, buf, 0x25U, expected);
        if (memcmp(buf + 0x25U, expected, 32U) != 0) {
            return OP3F_STATUS_SUCCESS;
        }
        ta->auth_validated = 1U;
        *out_ta_rc = 0U;
        return OP3F_STATUS_SUCCESS;
    }

    if (cmd_id == OP3F_TA_CMD_GET_DB_BLOB) {
        OP3F_ULONG need = mock_ta_db_size(ta);
        if (!is_read_from_ta || len != need) return OP3F_STATUS_SUCCESS;
        memset(buf, 0x5AU, len);
        op3f_wr_le32(buf, 0U, 0xBEEFF00DU);
        for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
            buf[4U + i] = ta->slot_used[i];
            op3f_wr_le32(buf, 12U + i * 4U, ta->slot_rev[i]);
        }
        op3f_wr_le32(buf, len - 4U, 0xB105F00DU);
        *out_ta_rc = 0U;
        return OP3F_STATUS_SUCCESS;
    }

    if (cmd_id == OP3F_TA_CMD_SET_TEMPLATE_DB) {
        if (is_read_from_ta || len < 0x40U) return OP3F_STATUS_SUCCESS;
        if (op3f_rd_le32(buf, 0U) != 0xBEEFF00DU ||
            op3f_rd_le32(buf, len - 4U) != 0xB105F00DU) {
            return OP3F_STATUS_SUCCESS;
        }
        for (OP3F_ULONG i = 0U; i < OP3F_MAX_SLOTS; ++i) {
            ta->slot_used[i] = buf[4U + i];
            ta->slot_rev[i]  = op3f_rd_le32(buf, 12U + i * 4U);
        }
        *out_ta_rc = 0U;
        return OP3F_STATUS_SUCCESS;
    }

    return OP3F_STATUS_INVALID_PARAMETER;
}

static const OP3F_TA_OPS k_mock_ops = {
    mock_ta_exec, mock_ta_shbuf, mock_alloc, mock_free
};

/* Helper: call op3f_hp_bridge_dispatch using ONE aliased buffer (simulating METHOD_BUFFERED!) */
static OP3F_NTSTATUS call_bridge_aliased(
    OP3F_STAGE2_STATE *s,
    MOCK_OP3_TA *ta,
    OP3F_UCHAR *buf,
    OP3F_ULONG in_len,
    OP3F_ULONG out_len,
    OP3F_ULONG *ret_len)
{
    return op3f_hp_bridge_dispatch(s, &k_mock_ops, ta, buf, in_len, buf, out_len, ret_len);
}

/* ---- Suite 5: Target 9 Lifecycle (Attach / Telemetry / Detach + Wake Re-arm) ---- */
static int test_hp_lifecycle(void) {
    MOCK_OP3_TA ta;
    memset(&ta, 0, sizeof(ta));
    ta.active_set_id = 0xFFFFFFFFU;
    OP3F_STAGE2_STATE s;
    op3f_stage2_init(&s);

    OP3F_UCHAR buf[0x80];
    OP3F_ULONG ret = 0U;

    /* (9, 2) Attach */
    memset(buf, 0, sizeof(buf));
    op3f_wr_le32(buf, 0U, 9U); op3f_wr_le32(buf, 4U, 2U);
    CHECK(call_bridge_aliased(&s, &ta, buf, 0x14U, 0x14U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(ret == 0x14U && op3f_rd_le32(buf, 8U) == 0U);
    CHECK(ta.active_set_id == 0U && ta.wake_rearm_count == 1U);

    /* (9, 3) Telemetry (0x42 B with -1 terminators at +0x12 and +0x26) */
    memset(buf, 0, sizeof(buf));
    op3f_wr_le32(buf, 0U, 9U); op3f_wr_le32(buf, 4U, 3U);
    CHECK(call_bridge_aliased(&s, &ta, buf, 0x42U, 0x42U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(ret == 0x42U && op3f_rd_le32(buf, 8U) == 0U);
    CHECK(buf[0x12] == 0xFFU && buf[0x13] == 0xFFU);
    CHECK(buf[0x26] == 0xFFU && buf[0x27] == 0xFFU);

    /* (9, 1) Detach re-arms 0x0C */
    memset(buf, 0, sizeof(buf));
    op3f_wr_le32(buf, 0U, 9U); op3f_wr_le32(buf, 4U, 1U);
    CHECK(call_bridge_aliased(&s, &ta, buf, 0x14U, 0x14U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(ret == 0x14U && op3f_rd_le32(buf, 8U) == 0U && ta.wake_rearm_count == 2U);

    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    CHECK(ta.live_allocs == 0);
    g_pass++;
    return 0;
}

/* ---- Suite 6: Full Multi-Touch Enrollment + Zero-Key HAT + Multi-Chunk Export & secure.db ---- */
static int test_hp_enroll_and_chunked_db(void) {
    MOCK_OP3_TA ta;
    memset(&ta, 0, sizeof(ta));
    ta.active_set_id = 0xFFFFFFFFU;
    /* Force > 64 KiB DB blob so BOTH (4,0x0C)/(4,0x0B) AND (10,0x04)/(10,0x03) exercise 2+ chunks! */
    ta.db_pad_bytes = 0x12000U;
    ta.enrol_script_progress[0] = 0U;   ta.enrol_script_res[0] = 3U; ta.enrol_script_rem[0] = 5U; /* low quality -> non-fatal hp_st=4 */
    ta.enrol_script_progress[1] = 20U;  ta.enrol_script_res[1] = 4U; ta.enrol_script_rem[1] = 4U; /* low coverage -> non-fatal hp_st=4 */
    ta.enrol_script_progress[2] = 60U;  ta.enrol_script_res[2] = 0U; ta.enrol_script_rem[2] = 2U; /* progress */
    ta.enrol_script_progress[3] = 100U; ta.enrol_script_res[3] = 0U; ta.enrol_script_rem[3] = 0U; /* complete! */

    OP3F_STAGE2_STATE s;
    op3f_stage2_init(&s);
    OP3F_UCHAR *io = (OP3F_UCHAR *)malloc(0x10100U);
    CHECK(io != NULL);
    OP3F_ULONG ret = 0U;

    /* (1, 0) BeginEnroll -> triggers 0x27 -> zero-key HAT -> 0x26 -> 0x03! */
    memset(io, 0, 0x38U);
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 0U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && s.AuthHandshakeOk == 1U && ta.auth_validated == 1U);

    /* (1, 1) Step 0: bad capture -> hp_st == 4 */
    memset(io, 0, 0x38U);
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 1U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 4U && op3f_rd_le32(io, 0x0CU) == 5U);

    /* (1, 1) Step 1: low coverage -> non-fatal hp_st == 4 */
    memset(io, 0, 0x38U);
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 1U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 4U && op3f_rd_le32(io, 0x0CU) == 4U);

    /* (1, 1) Step 2: good progress -> hp_st == 1 */
    memset(io, 0, 0x38U);
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 1U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 1U && op3f_rd_le32(io, 0x0CU) == 2U);

    /* (1, 1) Step 3: 100% -> hp_st == 0 */
    memset(io, 0, 0x38U);
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 1U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 0U);

    /* (1, 2) EndEnroll -> commits slot 0 -> returns non-zero tid=1 at +8, status=0 at +0x0C! */
    memset(io, 0, 0x38U);
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 2U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 1U && op3f_rd_le32(io, 0x0CU) == 0U);
    CHECK(ta.slot_used[0] == 1U && ta.wake_rearm_count == 1U);

    /* (10, 2) BindOwner -> 0 */
    memset(io, 0, 0x40U);
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 2U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x40U, 0x40U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U);

    /* (10, 4) Multi-chunk ExportTemplate for tid=1 */
    memset(io, 0, 0x2CU);
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 4U); op3f_wr_le32(io, 0x0CU, 1U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x2CU, 0x10024U, &ret) == OP3F_STATUS_SUCCESS);
    OP3F_ULONG exp_total = op3f_rd_le32(io, 8U);
    CHECK(exp_total == sizeof(OP3F_DB_META_HEADER) + mock_ta_db_size(&ta));
    CHECK(exp_total > OP3F_HP_MAX_CHUNK_BYTES); /* proves multi-chunk path! */

    OP3F_UCHAR *tpl1_blob = (OP3F_UCHAR *)malloc(exp_total);
    CHECK(tpl1_blob != NULL);
    OP3F_ULONG got = 0U;
    while (got < exp_total) {
        OP3F_ULONG want = exp_total - got;
        if (want > OP3F_HP_MAX_CHUNK_BYTES) want = OP3F_HP_MAX_CHUNK_BYTES;
        memset(io, 0, 0x2CU);
        op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 4U);
        op3f_wr_le32(io, 0x0CU, 1U); op3f_wr_le32(io, 0x10U, 0x2CU); op3f_wr_le32(io, 0x14U, want);
        CHECK(call_bridge_aliased(&s, &ta, io, 0x2CU, 0x10024U, &ret) == OP3F_STATUS_SUCCESS);
        CHECK(op3f_rd_le32(io, 8U) == want && op3f_rd_le32(io, 0x10U) == 0x2CU);
        memcpy(tpl1_blob + got, io + 0x2CU, want);
        got += want;
    }
    CHECK(op3f_rd_le32(tpl1_blob, 0U) == OP3F_DB_META_MAGIC);
    CHECK(op3f_rd_le32(tpl1_blob, 0x2CU) == 1U); /* ExportedTid == 1 */

    /* Enroll Finger #2 (slot 1 -> tid=2) so DB has 2 fingers (Generation=2) */
    ta.enrol_script_progress[0] = 100U; ta.enrol_script_res[0] = 0U; ta.enrol_script_rem[0] = 0U;
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 0U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 1U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 2U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 2U && op3f_rd_le32(io, 0x0CU) == 0U && ta.slot_used[1] == 1U);

    /* Export Finger #2 template blob too */
    memset(io, 0, 0x2CU);
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 4U); op3f_wr_le32(io, 0x0CU, 2U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x2CU, 0x10024U, &ret) == OP3F_STATUS_SUCCESS);
    OP3F_ULONG exp2_total = op3f_rd_le32(io, 8U);
    OP3F_UCHAR *tpl2_blob = (OP3F_UCHAR *)malloc(exp2_total);
    CHECK(tpl2_blob != NULL);
    got = 0U;
    while (got < exp2_total) {
        OP3F_ULONG want = exp2_total - got;
        if (want > OP3F_HP_MAX_CHUNK_BYTES) want = OP3F_HP_MAX_CHUNK_BYTES;
        memset(io, 0, 0x2CU);
        op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 4U);
        op3f_wr_le32(io, 0x0CU, 2U); op3f_wr_le32(io, 0x10U, 0x2CU); op3f_wr_le32(io, 0x14U, want);
        CHECK(call_bridge_aliased(&s, &ta, io, 0x2CU, 0x10024U, &ret) == OP3F_STATUS_SUCCESS);
        memcpy(tpl2_blob + got, io + 0x2CU, want);
        got += want;
    }

    /* (4, 9) + (4, 0x0C) Save full 2-finger secure.db across multiple chunks */
    memset(io, 0, 0x38U);
    op3f_wr_le32(io, 0U, 4U); op3f_wr_le32(io, 4U, 9U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U);
    OP3F_ULONG db_total = op3f_rd_le32(io, 0x0CU);
    CHECK(db_total == exp2_total);

    OP3F_UCHAR *sec_db = (OP3F_UCHAR *)malloc(db_total);
    CHECK(sec_db != NULL);
    got = 0U;
    while (got < db_total) {
        OP3F_ULONG want = db_total - got;
        if (want > OP3F_HP_MAX_CHUNK_BYTES) want = OP3F_HP_MAX_CHUNK_BYTES;
        memset(io, 0, 0x10U);
        op3f_wr_le32(io, 0U, 4U); op3f_wr_le32(io, 4U, 0x0CU); op3f_wr_le32(io, 0x0CU, want + 0x14U);
        CHECK(call_bridge_aliased(&s, &ta, io, 0x10U, 0x10008U, &ret) == OP3F_STATUS_SUCCESS);
        CHECK((OP3F_LONG)op3f_rd_le32(io, 8U) >= 0);
        memcpy(sec_db + got, io + 0x10U, want);
        got += want;
    }

    /* SIMULATE REBOOT: wipe TA RAM & driver Stage-2 state! */
    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    CHECK(ta.live_allocs == 0);
    memset(ta.slot_used, 0, sizeof(ta.slot_used));
    memset(ta.slot_rev, 0, sizeof(ta.slot_rev));
    ta.active_set_id = 0xFFFFFFFFU;
    op3f_stage2_init(&s);

    /* (4, 0x0B) Restore 2-finger secure.db across multiple chunks */
    OP3F_ULONG sent = 0U;
    while (sent < db_total) {
        OP3F_ULONG chunk = db_total - sent;
        if (chunk > OP3F_HP_MAX_CHUNK_BYTES) chunk = OP3F_HP_MAX_CHUNK_BYTES;
        memset(io, 0, 0x10U);
        op3f_wr_le32(io, 0U, 4U); op3f_wr_le32(io, 4U, 0x0BU); op3f_wr_le32(io, 0x0CU, db_total);
        memcpy(io + 0x10U, sec_db + sent, chunk);
        CHECK(call_bridge_aliased(&s, &ta, io, 0x10008U, 0x10U, &ret) == OP3F_STATUS_SUCCESS);
        CHECK(op3f_rd_le32(io, 8U) == 0U);
        sent += chunk;
    }
    CHECK(ta.slot_used[0] == 1U && ta.slot_used[1] == 1U && s.SlotTid[0] == 1U && s.SlotTid[1] == 2U);
    CHECK(s.DbGeneration == 2U && s.NextTid == 3U && ta.active_set_id == 0U);

    /* Verify (10, 0x03) with OLDER 1-finger tpl1_blob does NOT clobber 2-finger TZ DB! */
    memset(io, 0, 0x2CU);
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 3U); op3f_wr_le32(io, 0x0CU, 0U); /* prepare */
    CHECK(call_bridge_aliased(&s, &ta, io, 0x10008U, 0x2CU, &ret) == OP3F_STATUS_SUCCESS);
    sent = 0U;
    while (sent < exp_total) {
        OP3F_ULONG chunk = exp_total - sent;
        if (chunk > OP3F_HP_MAX_CHUNK_BYTES) chunk = OP3F_HP_MAX_CHUNK_BYTES;
        op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 3U); op3f_wr_le32(io, 0x0CU, exp_total);
        memcpy(io + 0x10U, tpl1_blob + sent, chunk);
        CHECK(call_bridge_aliased(&s, &ta, io, 0x10008U, 0x2CU, &ret) == OP3F_STATUS_SUCCESS);
        CHECK(op3f_rd_le32(io, 8U) == 0U);
        sent += chunk;
    }
    CHECK(ta.slot_used[0] == 1U && ta.slot_used[1] == 1U && s.DbGeneration == 2U);

    /* ---- Suite 7 (inline): Identify Match, Updated, NoMatch, Deletion Filter, All-Deleted ---- */
    /* Match slot 0 with updated template (id_res == 2) */
    ta.next_identify_res = 2U; ta.next_identify_slot = 0U;
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 3U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 1U);

    /* (1, 4) CheckTemplateUpdated -> returns 1 once, then 0 */
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 4U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 1U);
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 4U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 0U);

    /* Deletion test: user deleted Finger #1 (tid=1), so FpcEngineAdapter calls (1, 0x0A) + (10, 0x03) for tid=2 ONLY! */
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 0x0AU);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(s.HasAllowedFilter == 1U && s.AllowedSlotMask == 0U);

    /* Load ONLY tpl2_blob (ExportedTid == 2 -> slot 1) */
    sent = 0U;
    while (sent < exp2_total) {
        OP3F_ULONG chunk = exp2_total - sent;
        if (chunk > OP3F_HP_MAX_CHUNK_BYTES) chunk = OP3F_HP_MAX_CHUNK_BYTES;
        op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 3U); op3f_wr_le32(io, 0x0CU, exp2_total);
        memcpy(io + 0x10U, tpl2_blob + sent, chunk);
        CHECK(call_bridge_aliased(&s, &ta, io, 0x10008U, 0x2CU, &ret) == OP3F_STATUS_SUCCESS);
        sent += chunk;
    }
    CHECK(s.AllowedSlotMask == (1U << 1));

    /* Now Identify when Finger #1 (slot 0) touches -> MUST NOT MATCH because slot 0 was excluded! */
    ta.next_identify_res = 1U; ta.next_identify_slot = 0U;
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 3U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 0U);
    CHECK(ta.last_begin_identify_mask == (1U << 1));

    /* Finger #2 (slot 1) touches -> MATCHES tid=2! */
    ta.next_identify_res = 1U; ta.next_identify_slot = 1U;
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 3U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 2U);

    /* All templates deleted: (1, 0x0A) with ZERO (10, 0x03) calls -> Identify MUST NOT MATCH! */
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 0x0AU);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    ta.next_identify_res = 1U; ta.next_identify_slot = 1U;
    memset(io, 0, 0x38U); op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 3U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 0U);

    free(tpl1_blob);
    free(tpl2_blob);
    free(sec_db);
    free(io);
    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    CHECK(ta.live_allocs == 0);
    g_pass += 2; /* suites 6 + 7 */
    return 0;
}

/* ---- Suite 8: Windows Hello (10, 0x00) CreateKey + (10, 0x01) IdentifyFeatureSetSecure ---- */
static int test_hp_winhello_keys_and_hmac(void) {
    MOCK_OP3_TA ta;
    memset(&ta, 0, sizeof(ta));
    OP3F_STAGE2_STATE s;
    op3f_stage2_init(&s);

    OP3F_UCHAR io[512];
    OP3F_ULONG ret = 0U;
    const OP3F_UCHAR secret_key[32] = {
        0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,0x98,0xA9,0xBA,0xCB,0xDC,0xED,0xFE,0x0F,
        0x01,0x12,0x23,0x34,0x45,0x56,0x67,0x78,0x89,0x9A,0xAB,0xBC,0xCD,0xDE,0xEF,0xF0
    };

    /* (10, 0x00) Size query with out_cap=0 -> resp[+8] > 0 & resp[+0x10] == 32 (WINBIO_E_KEY_IDENTIFIER_BUFFER_TOO_SMALL) */
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 0U);
    op3f_wr_le32(io, 0x0CU, 0x2CU); op3f_wr_le32(io, 0x10U, 0U);
    op3f_wr_le32(io, 0x14U, 0x2CU); op3f_wr_le32(io, 0x18U, 32U);
    memcpy(io + 0x2CU, secret_key, 32U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x2CU + 32U, 0x2CU + 32U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 32U && op3f_rd_le32(io, 0x10U) == 32U);

    /* (10, 0x00) Real CreateKey with METHOD_BUFFERED in-place aliasing */
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 0U);
    op3f_wr_le32(io, 0x0CU, 0x2CU); op3f_wr_le32(io, 0x10U, 32U);
    op3f_wr_le32(io, 0x14U, 0x4CU); op3f_wr_le32(io, 0x18U, 32U);
    memcpy(io + 0x4CU, secret_key, 32U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x6CU, 0x6CU, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x0CU) == 0x2CU && op3f_rd_le32(io, 0x10U) == 32U);

    OP3F_UCHAR key_id[32], expected_kid[32];
    memcpy(key_id, io + 0x2CU, 32U);
    op3f_sha256(secret_key, 32U, expected_kid);
    CHECK(memcmp(key_id, expected_kid, 32U) == 0);

    /* (10, 0x01) IdentifyFeatureSetSecure with valid KeyId (METHOD_BUFFERED aliased!) */
    const OP3F_UCHAR sid[16] = { 1,2,0,0,0,0,0,5,32,0,0,0,32,2,0,0 };
    const OP3F_UCHAR nonce[32] = { 0xDE,0xAD,0xBE,0xEF,0x11,0x22,0x33,0x44 };
    OP3F_ULONG sid_off = 0x2CU;
    OP3F_ULONG kid_off = sid_off + 16U;
    OP3F_ULONG nonce_off = kid_off + 32U;
    OP3F_ULONG hmac_off = nonce_off + 32U;
    OP3F_ULONG total = hmac_off + 32U;

    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 1U);
    op3f_wr_le32(io, 0x0CU, sid_off);   op3f_wr_le32(io, 0x10U, 16U);
    op3f_wr_le32(io, 0x14U, kid_off);   op3f_wr_le32(io, 0x18U, 32U);
    op3f_wr_le32(io, 0x1CU, nonce_off); op3f_wr_le32(io, 0x20U, 32U);
    op3f_wr_le32(io, 0x24U, hmac_off);  op3f_wr_le32(io, 0x28U, 32U);
    memcpy(io + sid_off, sid, 16U);
    memcpy(io + kid_off, key_id, 32U);
    memcpy(io + nonce_off, nonce, 32U);
    CHECK(call_bridge_aliased(&s, &ta, io, total, total, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(op3f_rd_le32(io, 8U) == 0U && op3f_rd_le32(io, 0x24U) == hmac_off && op3f_rd_le32(io, 0x28U) == 32U);

    OP3F_UCHAR expected_sig[32];
    op3f_compute_winbio_auth_hmac(secret_key, 32U, sid, 16U, nonce, 32U, expected_sig);
    CHECK(memcmp(io + hmac_off, expected_sig, 32U) == 0);

    /* (10, 0x01) Unknown KeyId -> resp[+8] == -10 (FpcEngineAdapter maps to WINBIO_E_KEY_NOT_FOUND!) */
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 10U); op3f_wr_le32(io, 4U, 1U);
    op3f_wr_le32(io, 0x0CU, sid_off);   op3f_wr_le32(io, 0x10U, 16U);
    op3f_wr_le32(io, 0x14U, kid_off);   op3f_wr_le32(io, 0x18U, 32U);
    op3f_wr_le32(io, 0x1CU, nonce_off); op3f_wr_le32(io, 0x20U, 32U);
    op3f_wr_le32(io, 0x24U, hmac_off);  op3f_wr_le32(io, 0x28U, 32U);
    memcpy(io + sid_off, sid, 16U);
    memset(io + kid_off, 0xEE, 32U);
    memcpy(io + nonce_off, nonce, 32U);
    CHECK(call_bridge_aliased(&s, &ta, io, total, total, &ret) == OP3F_STATUS_SUCCESS);
    CHECK((OP3F_LONG)op3f_rd_le32(io, 8U) == -10);

    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    CHECK(ta.live_allocs == 0);
    g_pass++;
    return 0;
}

/* ---- Suite 9: Bounds, Malformed Inputs, Target 6 & Unknown Commands ---- */
static int test_hp_bounds_and_errors(void) {
    MOCK_OP3_TA ta;
    memset(&ta, 0, sizeof(ta));
    OP3F_STAGE2_STATE s;
    op3f_stage2_init(&s);
    OP3F_UCHAR buf[64];
    OP3F_ULONG ret = 0U;

    /* Too-small input/output */
    CHECK(call_bridge_aliased(&s, &ta, buf, 4U, 16U, &ret) == OP3F_STATUS_BUFFER_TOO_SMALL);
    CHECK(call_bridge_aliased(&s, &ta, buf, 8U, 8U, &ret) == OP3F_STATUS_BUFFER_TOO_SMALL);

    /* Target 6 debug retrieve image -> clean -1 */
    memset(buf, 0, sizeof(buf));
    op3f_wr_le32(buf, 0U, 6U); op3f_wr_le32(buf, 4U, 1U);
    CHECK(call_bridge_aliased(&s, &ta, buf, 0x14U, 0x14U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK((OP3F_LONG)op3f_rd_le32(buf, 8U) == -1);

    /* Unknown target 99 -> clean -1 */
    memset(buf, 0, sizeof(buf));
    op3f_wr_le32(buf, 0U, 99U); op3f_wr_le32(buf, 4U, 0U);
    CHECK(call_bridge_aliased(&s, &ta, buf, 0x10U, 0x10U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK((OP3F_LONG)op3f_rd_le32(buf, 8U) == -1);

    /* Oversized (4, 0x0B) total_sz -> clean -1, zero allocation */
    memset(buf, 0, sizeof(buf));
    op3f_wr_le32(buf, 0U, 4U); op3f_wr_le32(buf, 4U, 0x0BU); op3f_wr_le32(buf, 0x0CU, OP3F_MAX_DB_BYTES + 1U);
    CHECK(call_bridge_aliased(&s, &ta, buf, 0x20U, 0x10U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK((OP3F_LONG)op3f_rd_le32(buf, 8U) == -1 && ta.live_allocs == 0);

    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    g_pass++;
    return 0;
}

static int test_hp_enrol_milestone_pacing(void) {
    /* Prove 20-touch OP3 56x192 enrollment emits AT MOST 6 WINBIO_I_MORE_DATA steps (budget=6)
     * before returning hp_st=0 (S_OK) at 100%, so WinBioDataModel 0x800704D3 is impossible! */
    OP3F_STAGE2_STATE s;
    op3f_stage2_init(&s);
    MOCK_OP3_TA ta;
    memset(&ta, 0, sizeof(ta));
    OP3F_UCHAR io[0x38];
    OP3F_ULONG ret = 0U;

    /* Begin enrollment */
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 0U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(s.EnrollActive == 1U && s.EnrollUiStep == 0U && s.CachedEnrolValid == 0U);

    /* Simulate 20 accepted touches incrementing progress 5, 10, ..., 100% + 2 bad captures */
    OP3F_ULONG more_data_emitted = 0U;
    OP3F_ULONG complete_emitted = 0U;
    OP3F_ULONG bad_emitted = 0U;
    for (OP3F_ULONG t = 1U; t <= 20U; ++t) {
        OP3F_ULONG prog = t * 5U;
        OP3F_LONG hp_st = (prog >= 100U) ? 0 : 1;
        OP3F_ULONG emit_rem = 0U;
        if (op3f_s2_should_emit_enrol_step(&s, hp_st, prog, &emit_rem)) {
            s.CachedEnrolValid = 1U;
            s.CachedEnrolHpSt  = hp_st;
            s.CachedEnrolRem   = emit_rem;
            memset(io, 0, sizeof(io));
            op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 1U);
            CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
            CHECK(s.CachedEnrolValid == 0U);
            OP3F_LONG got_st = (OP3F_LONG)op3f_rd_le32(io, 8U);
            if (got_st == 1) more_data_emitted++;
            else if (got_st == 0) complete_emitted++;
        }
        /* Inject 3 consecutive bad captures (hp_st=4) after touch 7:
         * 1st & 2nd quietly absorbed, 3rd emitted and MUST NOT consume EnrollUiStep! */
        if (t == 7U) {
            OP3F_UCHAR prev_step = s.EnrollUiStep;
            CHECK(op3f_s2_should_emit_enrol_step(&s, 4, prog, &emit_rem) == 0U);
            CHECK(s.EnrolBadStreak == 1U);
            CHECK(op3f_s2_should_emit_enrol_step(&s, 4, prog, &emit_rem) == 0U);
            CHECK(s.EnrolBadStreak == 2U);
            CHECK(op3f_s2_should_emit_enrol_step(&s, 4, prog, &emit_rem) == 1U);
            CHECK(s.EnrolBadStreak == 3U);
            s.CachedEnrolValid = 1U;
            s.CachedEnrolHpSt  = 4;
            s.CachedEnrolRem   = emit_rem;
            memset(io, 0, sizeof(io));
            op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 1U);
            CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
            CHECK(op3f_rd_le32(io, 8U) == 4U && s.EnrollUiStep == prev_step);
            bad_emitted++;
        }
    }
    CHECK(more_data_emitted == 6U);
    CHECK(complete_emitted == 1U);
    CHECK(bad_emitted == 1U);
    CHECK(s.EnrollUiStep == 6U);

    /* Verify enrol_res=1 (num_images>=20) -> hp_st=0 (COMPLETE), enrol_res=2 (10 rejects) -> hp_st=-1 */
    ta.enrol_step_idx = 0U;
    ta.enrol_script_progress[0] = 95U; ta.enrol_script_res[0] = 1U; ta.enrol_script_rem[0] = 0U;
    ta.enrol_script_progress[1] = 50U; ta.enrol_script_res[1] = 2U; ta.enrol_script_rem[1] = 5U;
    OP3F_ULONG p0 = 0U, r0 = 0U, rem0 = 99U; OP3F_LONG st0 = -9;
    op3f_s2_exec_ta_enrol_step(&s, &k_mock_ops, &ta, &p0, &r0, &st0, &rem0);
    CHECK(st0 == 0 && rem0 == 0U);
    op3f_s2_exec_ta_enrol_step(&s, &k_mock_ops, &ta, &p0, &r0, &st0, &rem0);
    CHECK(st0 == -1);

    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    g_pass++;
    return 0;
}

/* ---- Suite 11: Quiet Dirty-Sensor Retry During Enrollment (hp_st==4 & cmd 0x1B) ---- */
static int test_hp_enrol_quiet_bad_retry(void) {
    OP3F_STAGE2_STATE s;
    op3f_stage2_init(&s);
    MOCK_OP3_TA ta;
    memset(&ta, 0, sizeof(ta));
    OP3F_UCHAR io[0x38];
    OP3F_ULONG ret = 0U;
    OP3F_ULONG emit_rem = 0U;

    /* Outside enrollment (Identify): cmd 0x1B bad capture emits immediately (never absorbed) */
    CHECK(s.EnrollActive == 0U);
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 1U);
    CHECK(s.EnrolBadStreak == 0U && s.EnrolBadAbsorbed == 0U);

    /* Begin enrollment -> EnrollActive == 1, EnrolBadStreak == 0 */
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 0U);
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(s.EnrollActive == 1U && s.EnrolBadStreak == 0U);

    /* 1. hp_st==4 path: 1st & 2nd bad absorbed, 3rd emitted */
    CHECK(op3f_s2_should_emit_enrol_step(&s, 4, 0U, &emit_rem) == 0U);
    CHECK(s.EnrolBadStreak == 1U && s.EnrolBadAbsorbed == 1U);
    CHECK(op3f_s2_should_emit_enrol_step(&s, 4, 0U, &emit_rem) == 0U);
    CHECK(s.EnrolBadStreak == 2U && s.EnrolBadAbsorbed == 2U);
    CHECK(op3f_s2_should_emit_enrol_step(&s, 4, 0U, &emit_rem) == 1U);
    CHECK(s.EnrolBadStreak == 3U && emit_rem == 6U);

    /* 2. Accepted sub-touch (hp_st==1, even below first 15% milestone) resets streak to 0! */
    CHECK(op3f_s2_should_emit_enrol_step(&s, 1, 8U, &emit_rem) == 0U);
    CHECK(s.EnrolBadStreak == 0U);

    /* Next 2 bads (via cmd 0x1B path) are absorbed again, 3rd emits POOR_QUALITY! */
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 0U);
    CHECK(s.EnrolBadStreak == 1U && s.EnrolBadAbsorbed == 3U);
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 0U);
    CHECK(s.EnrolBadStreak == 2U && s.EnrolBadAbsorbed == 4U);
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 1U);
    CHECK(s.EnrolBadStreak == 3U);

    /* 3. Good sub-touch crossing milestone resets streak; test mixed cmd 0x1B + cmd 0x04 bads */
    CHECK(op3f_s2_should_emit_enrol_step(&s, 1, 15U, &emit_rem) == 1U);
    CHECK(s.EnrolBadStreak == 0U && emit_rem == 6U);
    s.EnrollUiStep = 1U;

    /* Bad #1 via cmd 0x1B (absorbed), Bad #2 via hp_st==4 (absorbed), Bad #3 via cmd 0x1B (emitted) */
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 0U);
    CHECK(s.EnrolBadStreak == 1U);
    CHECK(op3f_s2_should_emit_enrol_step(&s, 4, 15U, &emit_rem) == 0U);
    CHECK(s.EnrolBadStreak == 2U);
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 1U);
    CHECK(s.EnrolBadStreak == 3U);

    /* Reset via good sub-touch, then test reverse mix: #1 hp_st==4, #2 cmd 0x1B, #3 hp_st==4 */
    CHECK(op3f_s2_should_emit_enrol_step(&s, 1, 20U, &emit_rem) == 0U);
    CHECK(s.EnrolBadStreak == 0U);
    CHECK(op3f_s2_should_emit_enrol_step(&s, 4, 20U, &emit_rem) == 0U);
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 0U);
    CHECK(op3f_s2_should_emit_enrol_step(&s, 4, 20U, &emit_rem) == 1U);
    CHECK(s.EnrolBadStreak == 3U && emit_rem == 5U);

    /* 4. TA 10-rejection lockout (enrol_res==2 -> hp_st==-1) is STILL immediate even at streak=1! */
    CHECK(op3f_s2_should_emit_enrol_step(&s, 1, 25U, &emit_rem) == 0U);
    CHECK(op3f_s2_should_emit_enrol_step(&s, 4, 25U, &emit_rem) == 0U);
    CHECK(s.EnrolBadStreak == 1U);
    ta.enrol_step_idx = 0U;
    ta.enrol_script_progress[0] = 25U; ta.enrol_script_res[0] = 2U; ta.enrol_script_rem[0] = 5U;
    OP3F_ULONG p0 = 0U, r0 = 0U, rem0 = 99U; OP3F_LONG st0 = 0;
    op3f_s2_exec_ta_enrol_step(&s, &k_mock_ops, &ta, &p0, &r0, &st0, &rem0);
    CHECK(st0 == -1);
    CHECK(op3f_s2_should_emit_enrol_step(&s, st0, p0, &emit_rem) == 1U);

    /* 5. 100% completion (hp_st==0) is STILL immediate even at streak=2 and resets streak to 0! */
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 0U);
    CHECK(s.EnrolBadStreak == 2U);
    CHECK(op3f_s2_should_emit_enrol_step(&s, 0, 100U, &emit_rem) == 1U);
    CHECK(emit_rem == 0U && s.EnrolBadStreak == 0U);

    /* 6. END_ENROL and BEGIN_ENROL both reset EnrolBadStreak to 0 */
    CHECK(op3f_s2_on_enrol_capture_bad(&s) == 0U);
    CHECK(s.EnrolBadStreak == 1U);
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 2U); /* END_ENROL */
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(s.EnrollActive == 0U && s.EnrolBadStreak == 0U);

    /* Re-begin enrollment with dirty leftover streak manually seeded -> BEGIN_ENROL clears it */
    s.EnrolBadStreak = 2U;
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 1U); op3f_wr_le32(io, 4U, 0U); /* BEGIN_ENROL */
    CHECK(call_bridge_aliased(&s, &ta, io, 0x38U, 0x38U, &ret) == OP3F_STATUS_SUCCESS);
    CHECK(s.EnrollActive == 1U && s.EnrolBadStreak == 0U);

    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    CHECK(ta.live_allocs == 0);
    g_pass++;
    return 0;
}

/* ---- Suite 12: the Hello key survives a restart of the driver ---- */
static OP3F_LONG hello_create(OP3F_STAGE2_STATE *s, MOCK_OP3_TA *ta, const OP3F_UCHAR *key, OP3F_ULONG len, OP3F_UCHAR id[32]) {
    OP3F_UCHAR io[256];
    OP3F_ULONG ret = 0U;
    memset(io, 0, sizeof(io));
    op3f_wr_le32(io, 0U, 10U);
    op3f_wr_le32(io, 0x0CU, 0x2CU); op3f_wr_le32(io, 0x10U, 32U);
    op3f_wr_le32(io, 0x14U, 0x4CU); op3f_wr_le32(io, 0x18U, len);
    memcpy(io + 0x4CU, key, len);
    if (call_bridge_aliased(s, ta, io, 0x4CU + len, sizeof(io), &ret) != OP3F_STATUS_SUCCESS) return -99;
    memcpy(id, io + 0x2CU, 32U);
    return (OP3F_LONG)op3f_rd_le32(io, 8U);
}

static OP3F_LONG hello_sign(OP3F_STAGE2_STATE *s, MOCK_OP3_TA *ta, const OP3F_UCHAR id[32], OP3F_UCHAR sig[32]) {
    OP3F_UCHAR io[0x2C + 16 + 32 + 32 + 32];
    OP3F_ULONG ret = 0U;
    memset(io, 0x5A, sizeof(io));
    op3f_wr_le32(io, 0U, 10U);    op3f_wr_le32(io, 4U, 1U);
    op3f_wr_le32(io, 0x0CU, 44U); op3f_wr_le32(io, 0x10U, 16U);
    op3f_wr_le32(io, 0x14U, 60U); op3f_wr_le32(io, 0x18U, 32U);
    op3f_wr_le32(io, 0x1CU, 92U); op3f_wr_le32(io, 0x20U, 32U);
    op3f_wr_le32(io, 0x24U, 124U); op3f_wr_le32(io, 0x28U, 32U);
    memcpy(io + 60, id, 32U);
    if (call_bridge_aliased(s, ta, io, sizeof(io), sizeof(io), &ret) != OP3F_STATUS_SUCCESS) return -99;
    memcpy(sig, io + 124, 32U);
    return (OP3F_LONG)op3f_rd_le32(io, 8U);
}

static int test_hello_key_over_restart(void) {
    MOCK_OP3_TA ta;
    OP3F_STAGE2_STATE s;
    OP3F_HELLO_KEY_STORE st, bad;
    OP3F_UCHAR key[OP3F_HELLO_KEY_MAX_LEN], id[32], before[32], after[32];
    memset(&ta, 0, sizeof(ta));
    op3f_stage2_init(&s);

    CHECK(op3f_hello_key_export(&s, &st) == 0U);                    /* nothing to store yet */
    for (OP3F_ULONG n = 1U; n <= 7U; ++n) {                         /* more keys than slots: always the newest is stored */
        OP3F_ULONG len = (n == 7U) ? OP3F_HELLO_KEY_MAX_LEN : 32U;
        for (OP3F_ULONG i = 0U; i < len; ++i) key[i] = (OP3F_UCHAR)(n * 31U + i);
        CHECK(hello_create(&s, &ta, key, len, id) == 0);
        CHECK(op3f_hello_key_export(&s, &st) == 1U);
        CHECK(st.KeyLen == len && memcmp(st.Key, key, len) == 0 && memcmp(st.KeyId, id, 32U) == 0);
        CHECK(op3f_hello_key_export(&s, &bad) == 0U);               /* stored only once */
    }
    CHECK(hello_sign(&s, &ta, id, before) == 0);
    CHECK(op3f_hello_key_export(&s, &bad) == 0U);                   /* using a key does not store it again */
    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);

    op3f_stage2_init(&s);                                           /* restart */
    CHECK(hello_sign(&s, &ta, id, after) == -10);                   /* the old behaviour: key not found */
    bad = st; bad.Key[5] ^= 1U;   CHECK(op3f_hello_key_import(&s, &bad, sizeof(bad)) == 0U);
    bad = st; bad.KeyId[0] ^= 1U; CHECK(op3f_hello_key_import(&s, &bad, sizeof(bad)) == 0U);
    bad = st; bad.KeyLen = 0U;    CHECK(op3f_hello_key_import(&s, &bad, sizeof(bad)) == 0U);
    bad = st; bad.KeyLen = 65U;   CHECK(op3f_hello_key_import(&s, &bad, sizeof(bad)) == 0U);
    bad = st; bad.Magic = 0U;     CHECK(op3f_hello_key_import(&s, &bad, sizeof(bad)) == 0U);
    bad = st; bad.Version = 9U;   CHECK(op3f_hello_key_import(&s, &bad, sizeof(bad)) == 0U);
    CHECK(op3f_hello_key_import(&s, &st, sizeof(st) - 1U) == 0U);
    CHECK(hello_sign(&s, &ta, id, after) == -10);                   /* damaged data left nothing behind */
    CHECK(op3f_hello_key_import(&s, &st, sizeof(st)) == 1U);
    CHECK(hello_sign(&s, &ta, id, after) == 0);
    CHECK(memcmp(before, after, 32U) == 0);                         /* the same signature as before the restart */
    CHECK(op3f_hello_key_export(&s, &bad) == 0U);                   /* a loaded key is not stored again */

    key[0] ^= 0xFFU;                                                /* Windows makes a new key: both work, the new one is stored */
    CHECK(hello_create(&s, &ta, key, 32U, id) == 0);
    CHECK(op3f_hello_key_export(&s, &st) == 1U && memcmp(st.KeyId, id, 32U) == 0);
    CHECK(hello_sign(&s, &ta, id, after) == 0);
    op3f_stage2_cleanup(&s, &k_mock_ops, &ta);
    CHECK(ta.live_allocs == 0);
    g_pass++;
    return 0;
}

int main(void) {
    if (test_struct_layouts()) return 1;
    if (test_wbdi_payloads()) return 1;
    if (test_ta_helpers()) return 1;
    if (test_crypto_vectors()) return 1;
    if (test_hp_lifecycle()) return 1;
    if (test_hp_enroll_and_chunked_db()) return 1;
    if (test_hp_winhello_keys_and_hmac()) return 1;
    if (test_hp_bounds_and_errors()) return 1;
    if (test_hp_enrol_milestone_pacing()) return 1;
    if (test_hp_enrol_quiet_bad_retry()) return 1;
    if (test_hello_key_over_restart()) return 1;
    printf("ALL %d/12 OP3FPCWBDI STAGE-1+2 UNIT TEST SUITES PASSED\n", g_pass);
    return 0;
}
