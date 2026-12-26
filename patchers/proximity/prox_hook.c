/*
 * OnePlus 3 (A3003) SLPI Proximity QMI Sanitizer for qcipcrouter8996.sys (ARMv7 Thumb-2).
 *
 * Root cause:
 *   OP3 SLPI (qcslpi8996.op3.mbn) APDS-9921/9922 & CM36686 drivers bit-pack raw 11-bit PS ADC
 *   and binary NEAR/FAR into Q16 sample[0]: ((raw_ps & 0xFFFE) + is_near) << 16.
 *   HP Elite x3 qcSensors8996.dll!CProximitySensor consumes SNS_SAM_SENSOR_THRESH (QMI svc 0x0115)
 *   for sensor_id=0x28, data_type=0 and checks ((float)sample[0] / 65536.0f) != 0.0f.
 *   Because open-air crosstalk raw_ps >= 2 makes sample[0] non-zero even when FAR (bit 16 == 0),
 *   Windows Phone always sees IsDetected=TRUE (NEAR) and turns the screen off during voice calls.
 *
 * Fix:
 *   Track the registered IPC Router (proc_id, port_id) of SNS_SAM_SENSOR_THRESH (svc 0x0115),
 *   track which active algorithm instance_id(s) were enabled for sensor_id=0x28, data_type=0
 *   (leaving ALS 0x28/1 and all other sensors/services 100% untouched), and mask sample[0] &= 0x00010000
 *   in-place on REPORT_IND (0x05), BATCH_IND (0x22), and GET_REPORT_RESP (0x04).
 */

#include <stdint.h>

#define QMI_SVC_SNS_SAM_SENSOR_THRESH 0x0115u
#define SNS_SMGR_ID_PROX_LIGHT        0x28u
#define SNS_SMGR_DATA_TYPE_PRIMARY    0x00u

#define QMI_CTRL_REQ  0x00u
#define QMI_CTRL_RESP 0x02u
#define QMI_CTRL_IND  0x04u

#define MSG_ENABLE_REQ      0x0002u
#define MSG_ENABLE_RESP     0x0002u
#define MSG_GET_REPORT_RESP 0x0004u
#define MSG_REPORT_IND      0x0005u
#define MSG_BATCH_IND       0x0022u

#define PENDING_SLOTS 16u

typedef struct {
    uint32_t client;
    uint16_t txn_id;
    uint16_t pad;
} pending_slot_t;

typedef struct {
    uint32_t thresh_valid;        /* +0x000 */
    uint32_t thresh_proc;         /* +0x004 */
    uint32_t thresh_port;         /* +0x008 */
    uint32_t pending_cursor;      /* +0x00C */
    pending_slot_t pending[16];   /* +0x010..+0x08F */
    uint8_t  prox_inst[256];      /* +0x090..+0x18F */
    uint32_t cnt_reg;             /* +0x190 */
    uint32_t cnt_en_req;          /* +0x194 */
    uint32_t cnt_en_resp;         /* +0x198 */
    uint32_t cnt_sanitized;       /* +0x19C */
} prox_state_t;

extern prox_state_t *prox_get_state(void);

static inline void dmb_ish(void) {
    __asm__ volatile("dmb ish" ::: "memory");
}

static inline uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}

static inline uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* Mask little-endian Q16 sample[0] in-place: val &= 0x00010000 (alignment-safe). */
static inline void mask_prox_q16(uint8_t *p) {
    p[0] = 0u;
    p[1] = 0u;
    p[2] = (uint8_t)(p[2] & 1u);
    p[3] = 0u;
}

void prox_on_reg_server(const uint32_t *service, const uint32_t *addr, const void *xport) {
    if (!service || !addr || !xport) {
        return;
    }
    if (service[0] != QMI_SVC_SNS_SAM_SENSOR_THRESH) {
        return;
    }
    prox_state_t *st = prox_get_state();
    uint32_t proc = addr[0];
    uint32_t port = addr[1];

    if (!st->thresh_valid || st->thresh_proc != proc || st->thresh_port != port) {
        st->thresh_valid = 0u;
        dmb_ish();

        volatile uint32_t *p_pend = (volatile uint32_t *)&st->pending[0];
        for (uint32_t i = 0u; i < (sizeof(st->pending) / 4u); i++) {
            p_pend[i] = 0u;
        }
        volatile uint8_t *p_inst = (volatile uint8_t *)&st->prox_inst[0];
        for (uint32_t i = 0u; i < 256u; i++) {
            p_inst[i] = 0u;
        }
        st->pending_cursor = 0u;
        st->thresh_proc = proc;
        st->thresh_port = port;
        dmb_ish();
        st->thresh_valid = 1u;
    }
    st->cnt_reg++;
}

void prox_on_tx(uint32_t client, const uint32_t *dest_addr, const uint8_t *buf, uint32_t len) {
    prox_state_t *st = prox_get_state();
    if (!st->thresh_valid || !dest_addr || !buf || len < 7u) {
        return;
    }
    if (dest_addr[0] != st->thresh_proc || dest_addr[1] != st->thresh_port) {
        return;
    }
    if (buf[0] != QMI_CTRL_REQ) {
        return;
    }
    uint16_t txn_id = rd_u16(buf + 1);
    uint16_t msg_id = rd_u16(buf + 3);
    if (msg_id != MSG_ENABLE_REQ) {
        return;
    }

    uint32_t tlv_len = rd_u16(buf + 5);
    uint32_t avail = len - 7u;
    uint32_t end = 7u + (tlv_len < avail ? tlv_len : avail);

    uint8_t has_sensor = 0u, sensor_id = 0u;
    uint8_t has_dtype = 0u, data_type = 0u;
    uint32_t pos = 7u;
    while (pos + 3u <= end) {
        uint8_t tag = buf[pos];
        uint32_t tlen = rd_u16(buf + pos + 1u);
        pos += 3u;
        if (tlen > end - pos) {
            break;
        }
        if (tag == 0x01u && tlen == 1u) {
            sensor_id = buf[pos];
            has_sensor = 1u;
        } else if (tag == 0x02u && tlen == 1u) {
            data_type = buf[pos];
            has_dtype = 1u;
        }
        pos += tlen;
    }

    if (has_sensor && has_dtype &&
        sensor_id == SNS_SMGR_ID_PROX_LIGHT &&
        data_type == SNS_SMGR_DATA_TYPE_PRIMARY &&
        client != 0u) {
        /* Record (client, txn_id) in free slot or round-robin slot */
        uint32_t chosen = PENDING_SLOTS;
        for (uint32_t i = 0u; i < PENDING_SLOTS; i++) {
            if (st->pending[i].client == 0u) {
                chosen = i;
                break;
            }
        }
        if (chosen == PENDING_SLOTS) {
            chosen = (st->pending_cursor++) & (PENDING_SLOTS - 1u);
        }
        st->pending[chosen].txn_id = txn_id;
        dmb_ish();
        st->pending[chosen].client = client;
        st->cnt_en_req++;
    }
}

void prox_on_rx(uint32_t client, uint8_t *buf, uint32_t len) {
    prox_state_t *st = prox_get_state();
    if (!st->thresh_valid || !buf || len < 7u) {
        return;
    }
    /* Both rx_cb and EvtIoRead write 8-byte src_addr immediately before qmi_buf */
    uint32_t src_proc = rd_u32(buf - 8);
    uint32_t src_port = rd_u32(buf - 4);
    if (src_proc != st->thresh_proc || src_port != st->thresh_port) {
        return;
    }

    uint8_t ctrl = buf[0];
    uint16_t txn_id = rd_u16(buf + 1);
    uint16_t msg_id = rd_u16(buf + 3);
    uint32_t tlv_len = rd_u16(buf + 5);
    uint32_t avail = len - 7u;
    uint32_t end = 7u + (tlv_len < avail ? tlv_len : avail);

    if (ctrl == QMI_CTRL_RESP && msg_id == MSG_ENABLE_RESP) {
        uint8_t has_resp = 0u, resp_res = 1u;
        uint8_t has_inst = 0u, inst_id = 0u;
        uint32_t pos = 7u;
        while (pos + 3u <= end) {
            uint8_t tag = buf[pos];
            uint32_t tlen = rd_u16(buf + pos + 1u);
            pos += 3u;
            if (tlen > end - pos) {
                break;
            }
            if (tag == 0x02u && tlen >= 2u) {
                resp_res = buf[pos];
                has_resp = 1u;
            } else if (tag == 0x10u && tlen == 1u) {
                inst_id = buf[pos];
                has_inst = 1u;
            }
            pos += tlen;
        }

        uint8_t is_prox = 0u;
        if (client != 0u) {
            for (uint32_t i = 0u; i < PENDING_SLOTS; i++) {
                if (st->pending[i].client == client && st->pending[i].txn_id == txn_id) {
                    st->pending[i].client = 0u;
                    is_prox = 1u;
                    break;
                }
            }
        }
        if (has_resp && resp_res == 0u && has_inst) {
            st->prox_inst[inst_id] = is_prox;
            if (is_prox) {
                st->cnt_en_resp++;
            }
        }
        return;
    }

    if (ctrl == QMI_CTRL_IND && msg_id == MSG_REPORT_IND) {
        uint8_t has_inst = 0u, inst_id = 0u;
        uint8_t *sample_p = (uint8_t *)0;
        uint32_t pos = 7u;
        while (pos + 3u <= end) {
            uint8_t tag = buf[pos];
            uint32_t tlen = rd_u16(buf + pos + 1u);
            pos += 3u;
            if (tlen > end - pos) {
                break;
            }
            if (tag == 0x01u && tlen == 1u) {
                inst_id = buf[pos];
                has_inst = 1u;
            } else if (tag == 0x03u && tlen >= 4u) {
                sample_p = buf + pos;
            }
            pos += tlen;
        }
        if (has_inst && st->prox_inst[inst_id] && sample_p) {
            mask_prox_q16(sample_p);
            st->cnt_sanitized++;
        }
        return;
    }

    if (ctrl == QMI_CTRL_IND && msg_id == MSG_BATCH_IND) {
        uint8_t has_inst = 0u, inst_id = 0u;
        uint8_t *batch_p = (uint8_t *)0;
        uint32_t batch_len = 0u;
        uint32_t pos = 7u;
        while (pos + 3u <= end) {
            uint8_t tag = buf[pos];
            uint32_t tlen = rd_u16(buf + pos + 1u);
            pos += 3u;
            if (tlen > end - pos) {
                break;
            }
            if (tag == 0x01u && tlen == 1u) {
                inst_id = buf[pos];
                has_inst = 1u;
            } else if (tag == 0x02u && tlen >= 1u) {
                batch_p = buf + pos;
                batch_len = tlen;
            }
            pos += tlen;
        }
        if (has_inst && st->prox_inst[inst_id] && batch_p) {
            uint32_t cnt = batch_p[0];
            uint32_t max_cnt = (batch_len - 1u) >> 4;
            if (cnt > max_cnt) {
                cnt = max_cnt;
            }
            for (uint32_t i = 0u; i < cnt; i++) {
                /* Each batch item is 16 bytes: { u32 timestamp; int32 sample[3]; } */
                mask_prox_q16(batch_p + 1u + (i << 4) + 4u);
                st->cnt_sanitized++;
            }
        }
        return;
    }

    if (ctrl == QMI_CTRL_RESP && msg_id == MSG_GET_REPORT_RESP) {
        uint8_t has_inst = 0u, inst_id = 0u;
        uint8_t *sample_p = (uint8_t *)0;
        uint32_t pos = 7u;
        while (pos + 3u <= end) {
            uint8_t tag = buf[pos];
            uint32_t tlen = rd_u16(buf + pos + 1u);
            pos += 3u;
            if (tlen > end - pos) {
                break;
            }
            if (tag == 0x10u && tlen == 1u) {
                inst_id = buf[pos];
                has_inst = 1u;
            } else if (tag == 0x12u && tlen >= 4u) {
                sample_p = buf + pos;
            }
            pos += tlen;
        }
        if (has_inst && st->prox_inst[inst_id] && sample_p) {
            mask_prox_q16(sample_p);
            st->cnt_sanitized++;
        }
    }
}
