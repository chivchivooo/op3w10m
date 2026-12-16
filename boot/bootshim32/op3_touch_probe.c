/* OnePlus 3 touchscreen probe (Synaptics S3320, RMI4 over I2C), run from the
 * BOOTARM StartImage hook before Windows. Writes only SoC clock/pin/QUP registers;
 * the PMIC is only read (SPMI observer). Results are drawn on the panel, then the
 * phone resets (PSCI) back to fastboot.
 *
 * Hardware (from the live TWRP kernel, 2026-12-11):
 *   I2C: BLSP2 QUP6 = 0x075BA000 (Linux i2c-12), slave 0x20, pins GPIO87/88 func 3
 *   GPIO49 = 1V8 enable (out), GPIO89 = reset (out), GPIO125 = IRQ (in)
 *   vdd_2v8 = PM8994 LDO22 (3.0 V), vcc_i2c = PM8994 S4 (1.8 V, always on)
 */
#include <stdint.h>

#define EXT __attribute__((section(".dxe_ext.text")))
#define EXT_RO __attribute__((section(".dxe_ext.rodata")))
#define EXT_RW __attribute__((section(".dxe_ext.data")))

extern void op3_trace_screen_begin(void);
extern void op3_trace_line(uint32_t row, const char *label, uint32_t value);
extern void op3_trace_screen_end(uint32_t rows);
extern void op3_boot_trace_reboot(uint32_t seconds) __attribute__((noreturn));

#define GCC_BASE      0x00300000U
#define TLMM_BASE     0x01010000U
#ifdef OP3_TOUCHKEY_PROBE
#define QUP_BASE      0x075B6000U
#else
#define QUP_BASE      0x075BA000U
#endif
#define SPMI_CORE     0x0400F000U
#define SPMI_OBSRVR   0x04C00000U
#define SPMI_CNFG     0x0400A000U

#define GCC_BLSP2_AHB_CBCR        (GCC_BASE + 0x25004U)
#define GCC_BRANCH_VOTE           (GCC_BASE + 0x52004U)   /* bit 15: BLSP2 AHB */
#define GCC_QUP5_I2C_CBCR         (GCC_BASE + 0x2E008U)
#define GCC_QUP6_I2C_CBCR         (GCC_BASE + 0x30008U)
#define GCC_QUP6_I2C_CMD_RCGR     (GCC_BASE + 0x30020U)

#define TLMM_CFG(n)   (TLMM_BASE + 0x1000U * (n))
#define TLMM_IO(n)    (TLMM_BASE + 0x1000U * (n) + 4U)

/* QUP registers */
#define QUP_CONFIG        0x000U
#define QUP_STATE         0x004U
#define QUP_IO_MODE       0x008U
#define QUP_SW_RESET      0x00CU
#define QUP_OPERATIONAL   0x018U
#define QUP_ERROR_FLAGS   0x01CU
#define QUP_ERROR_FLAGS_EN 0x020U
#define QUP_OPERATIONAL_MASK 0x028U
#define QUP_HW_VERSION    0x030U
#define QUP_OUT_FIFO      0x110U
#define QUP_MX_WRITE_CNT  0x150U
#define QUP_MX_READ_CNT   0x208U
#define QUP_IN_FIFO       0x218U
#define QUP_I2C_CLK_CTL   0x400U
#define QUP_I2C_STATUS    0x404U
#define QUP_I2C_MASTER_GEN 0x408U

#define QUP_STATE_VALID   (1U << 2)
#define QUP_RUN           1U
#define QUP_PAUSE         3U
#define QUP_REPACK_EN     ((1U << 15) | (1U << 14))
#define OUT_NOT_EMPTY     (1U << 4)
#define IN_NOT_EMPTY      (1U << 5)
#define OUT_SVC           (1U << 8)
#define IN_SVC            (1U << 9)
#define TAG_START         (1U << 8)
#define TAG_DATA          (2U << 8)
#define TAG_STOP          (3U << 8)
#define TAG_REC           (4U << 8)
#define I2C_STATUS_ERRMASK 0x038000FCU

#define TS_ADDR 0x20U

static inline uint32_t rd(uint32_t a) { return *(volatile uint32_t *)(uintptr_t)a; }
static inline void wr(uint32_t a, uint32_t v) { *(volatile uint32_t *)(uintptr_t)a = v; __asm__ volatile("dsb sy" ::: "memory"); }

static EXT uint64_t ticks(void) {
    uint32_t lo, hi;
    __asm__ volatile("isb; mrrc p15, 0, %0, %1, c14" : "=r"(lo), "=r"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static EXT void udelay(uint32_t us) {
    uint64_t end = ticks() + (uint64_t)us * 19U + (uint64_t)us / 5U;   /* 19.2 MHz */
    while (ticks() < end) {
    }
}

static EXT int wait_bits(uint32_t addr, uint32_t mask, uint32_t want, uint32_t us) {
    uint64_t end = ticks() + (uint64_t)us * 19U;
    while ((rd(addr) & mask) != want) {
        if (ticks() > end) {
            return -1;
        }
    }
    return 0;
}

/* ---- SPMI (PMIC arbiter v2), read-only observer access ---- */
static EXT int32_t spmi_apid(uint32_t ppid) {
    for (uint32_t apid = 0; apid < 512U; ++apid) {
        uint32_t v = rd(SPMI_CORE + 0x800U + 4U * apid);
        if (((v >> 8) & 0xFFFU) == ppid) {
            return (int32_t)apid;
        }
    }
    return -1;
}

static EXT uint32_t spmi_read(uint32_t apid, uint32_t reg) {
    uint32_t base = SPMI_OBSRVR + 0x8000U * apid;   /* EE 0 */
    wr(base + 0x00U, (1U << 27) | ((reg & 0xFFU) << 4) | 0U);   /* EXT_READL, 1 byte */
    if (wait_bits(base + 0x08U, 1U, 1U, 20000U) != 0) {
        return 0xEEEE0000U | (rd(base + 0x08U) & 0xFFFFU);
    }
    uint32_t st = rd(base + 0x08U);
    if (st != 1U) {
        return 0xEE000000U | st;
    }
    return rd(base + 0x18U) & 0xFFU;
}

#define SPMI_CHNLS    0x04400000U

static EXT uint32_t spmi_write(uint32_t apid, uint32_t reg, uint32_t val) {
    uint32_t base = SPMI_CHNLS + 0x8000U * apid;    /* EE 0 */
    wr(base + 0x10U, val & 0xFFU);                    /* WDATA0 */
    wr(base + 0x00U, (0U << 27) | ((reg & 0xFFU) << 4) | 0U);   /* EXT_WRITEL, 1 byte */
    if (wait_bits(base + 0x08U, 1U, 1U, 20000U) != 0) {
        return 0xEEEE0000U | (rd(base + 0x08U) & 0xFFFFU);
    }
    return rd(base + 0x08U);                          /* 1 = done, other bits: fail/denied/dropped */
}

/* ---- Minimal RPM glink client (as Linux drivers/rpmsg/qcom_glink_rpm.c +
 * qcom_glink_native.c, intentless) and one RPM request (qcom_smd_rpm.c format). ---- */
#define RPM_MSG_RAM      0x00068000U
#define RPM_MSG_RAM_SIZE 0x6000U
#define RPM_TOC_SIZE     256U
#define RPM_TOC_MAGIC    0x67727430U      /* grt0 */
#define RPM_TX_FIFO_ID   0x61703272U      /* ap2r */
#define RPM_RX_FIFO_ID   0x72326170U      /* r2ap */
#define APCS_IPC         0x09820010U      /* bit 0 -> RPM */

struct gpipe { uint32_t tail, head, fifo, len; };
static struct gpipe g_tx EXT_RW, g_rx EXT_RW;
static uint32_t gl_toc EXT_RW;

static EXT int glink_toc(void) {
    uint32_t toc = RPM_MSG_RAM + RPM_MSG_RAM_SIZE - RPM_TOC_SIZE;
    if (rd(toc) != RPM_TOC_MAGIC) {
        toc = RPM_MSG_RAM + 0x8000U - RPM_TOC_SIZE;     /* UEFI maps 32 KiB of MSG RAM */
        if (rd(toc) != RPM_TOC_MAGIC) return -1;
    }
    uint32_t n = rd(toc + 4U), got = 0;
    if (n > 20U) return -1;
    gl_toc = toc;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t e = toc + 8U + 12U * i;
        uint32_t id = rd(e), off = rd(e + 4U), size = rd(e + 8U);
        struct gpipe *p = (id == RPM_TX_FIFO_ID) ? &g_tx : (id == RPM_RX_FIFO_ID) ? &g_rx : 0;
        if (!p || off >= 0x8000U) continue;
        p->tail = RPM_MSG_RAM + off;
        p->head = RPM_MSG_RAM + off + 4U;
        p->fifo = RPM_MSG_RAM + off + 8U;
        p->len = size;
        got |= (p == &g_tx) ? 1U : 2U;
    }
    return got == 3U ? 0 : -2;
}

static EXT uint32_t rx_avail(void) {
    uint32_t h = rd(g_rx.head), t = rd(g_rx.tail);
    return (h < t) ? g_rx.len - t + h : h - t;
}

static EXT uint32_t rx_word(uint32_t off) {       /* off: byte offset from tail, 4-aligned */
    uint32_t t = rd(g_rx.tail) + off;
    if (t >= g_rx.len) t -= g_rx.len;
    return rd(g_rx.fifo + t);
}

static EXT void rx_advance(uint32_t n) {
    uint32_t t = rd(g_rx.tail) + n;
    if (t >= g_rx.len) t -= g_rx.len;
    wr(g_rx.tail, t);
}

/* Write a message made of 32-bit words; total padded to 8 bytes. */
static EXT int tx_words(const uint32_t *w, uint32_t nwords) {
    uint32_t bytes = (nwords * 4U + 7U) & ~7U;
    uint32_t h = rd(g_tx.head), t = rd(g_tx.tail);
    uint32_t avail = (t <= h) ? g_tx.len - h + t : t - h;
    if (avail <= bytes) return -1;
    for (uint32_t i = 0; i < bytes / 4U; ++i) {
        wr(g_tx.fifo + h, (i < nwords) ? w[i] : 0U);
        h += 4U;
        if (h >= g_tx.len) h -= g_tx.len;
    }
    wr(g_tx.head, h);
    wr(APCS_IPC, 1U);
    return 0;
}

#define GL_VERSION      0U
#define GL_VERSION_ACK  1U
#define GL_OPEN         2U
#define GL_OPEN_ACK     4U
#define GL_INTENT       5U
#define GL_TX_DATA      9U
#define GL_LCID         1U

/* Process received commands until `want` bits are all set or timeout.
 * bits: 1 version done, 2 our open acked, 4 remote opened rpm_requests, 8 data received */
static uint32_t gl_state EXT_RW;
static uint32_t gl_rcid EXT_RW;
static uint32_t gl_log[2 * 160] EXT_RW;
static uint32_t gl_rekicks EXT_RW;
static uint32_t gl_trace[32] EXT_RW;     /* (tag, txtail, txhead, ticks_lo) */
static uint32_t gl_ntrace EXT_RW;
static uint32_t gl_trace_rb[8] EXT_RW;
static EXT void gtrace(uint32_t tag) {
    if (gl_ntrace < 8U) {
        uint32_t *t = &gl_trace[4U * gl_ntrace++];
        t[0] = tag; t[1] = rd(g_tx.tail); t[2] = rd(g_tx.head); t[3] = (uint32_t)ticks();
    }
}
static uint32_t gl_nlog EXT_RW;

static EXT void glink_poll(uint32_t want, uint32_t us) {
    uint64_t end = ticks() + (uint64_t)us * 19U;
    uint64_t next_kick = ticks() + 19U * 20000U;
    while ((gl_state & want) != want && ticks() < end) {
        if (ticks() > next_kick) {
            next_kick = ticks() + 19U * 20000U;
            if (0) {                                   /* re-kick disabled: hammering IPC reset the phone */
                wr(APCS_IPC, 1U);
                ++gl_rekicks;
            }
        }
        if (rx_avail() < 8U) continue;
        uint32_t w0 = rx_word(0), w1 = rx_word(4);
        uint32_t cmd = w0 & 0xFFFFU, p1 = w0 >> 16, p2 = w1, adv = 8U;
        if (gl_nlog < 160U) {
            gl_log[2U * gl_nlog] = w0;
            gl_log[2U * gl_nlog + 1U] = w1;
            ++gl_nlog;
        }
        switch (cmd) {
        case GL_VERSION: {
            uint32_t ack[2] = { GL_VERSION_ACK | (1U << 16), 0U };
            tx_words(ack, 2U);
            gl_state |= 1U;
            break;
        }
        case GL_VERSION_ACK:
            gl_state |= 1U;
            break;
        case GL_OPEN_ACK:
            if (p1 == GL_LCID) gl_state |= 2U;
            break;
        case GL_OPEN: {
            adv = (8U + p2 + 7U) & ~7U;
            /* name starts at +8: check the first 4 chars "rpm_" */
            if (rx_word(8) == 0x5F6D7072U) {
                uint32_t ack[2] = { GL_OPEN_ACK | (p1 << 16), 0U };
                gl_rcid = p1;
                tx_words(ack, 2U);
                gl_state |= 4U;
            }
            break;
        }
        case GL_INTENT:
            adv = (8U + 8U * p2 + 7U) & ~7U;
            break;
        case GL_TX_DATA: {
            uint32_t chunk = rx_word(8);
            adv = (16U + chunk + 7U) & ~7U;
            gl_state |= 8U;
            break;
        }
        default:
            break;
        }
        if (adv > rx_avail()) {           /* incomplete message: wait for the rest */
            if (gl_nlog) --gl_nlog;
            continue;
        }
        rx_advance(adv);
    }
}

/* returns stage: 1 TOC bad, 2 no version, 3 open not completed, 4 sent but no reply, 5 reply */
static EXT uint32_t rpm_glink_session(uint32_t ldo, uint32_t microvolts);

static EXT uint32_t rpm_glink_ldo(const uint8_t *bs, uint32_t ldo, uint32_t microvolts) {
    /* HP GlinkDxe polls the same apps<->RPM FIFOs from timer events and steals RPM's
     * replies; block all event callbacks while we own the link. */
    typedef uint32_t (*raise_tpl_fn)(uint32_t);
    typedef void (*restore_tpl_fn)(uint32_t);
    uint32_t old = (*(raise_tpl_fn *)(bs + 0x18U))(31U);   /* TPL_HIGH_LEVEL */
    uint32_t r = rpm_glink_session(ldo, microvolts);
    (*(restore_tpl_fn *)(bs + 0x1CU))(old);
    return r;
}

static EXT uint32_t fifo_wrap(uint32_t off) {
    return (off >= g_tx.len) ? off - g_tx.len : off;
}

static EXT uint32_t rpm_glink_session(uint32_t ldo, uint32_t microvolts) {
    if (glink_toc() != 0) return 1U;
    gl_state = 0;
    volatile uint32_t m[17];
    uint32_t h0;
    gtrace(0x10U);
    /* Phase A: continue LK's open session (rpm_requests on lcid 1): request right away. */
    m[0] = GL_TX_DATA | (GL_LCID << 16); m[1] = 0U; m[2] = 52U; m[3] = 0U;
    m[4] = 0x00716572U; m[5] = 44U;                               /* 'req', length */
    m[6] = 0x40U; m[7] = 0U; m[8] = 0x616f646cU; m[9] = ldo; m[10] = 24U;   /* msg 0x40, active, 'ldoa' */
    m[11] = 0x6e657773U; m[12] = 4U; m[13] = 1U;                  /* 'swen' = 1 */
    m[14] = 0x00007675U; m[15] = 4U; m[16] = microvolts;          /* 'uv' */
    h0 = rd(g_tx.head);
    tx_words((const uint32_t *)m, 17U);
    gl_trace_rb[0] = rd(g_tx.fifo + h0); gl_trace_rb[1] = rd(g_tx.fifo + fifo_wrap(h0 + 0x20U));
    gtrace(0x11U);
    glink_poll(8U, 300000U);
    gtrace(0x12U);
    if (gl_state & 8U) return 6U;                                  /* acked in phase A */
    /* Phase B: fresh handshake. */
    m[0] = GL_VERSION | (1U << 16); m[1] = 0U;
    h0 = rd(g_tx.head);
    tx_words((const uint32_t *)m, 2U);
    gl_trace_rb[2] = rd(g_tx.fifo + h0);
    glink_poll(1U, 500000U);
    gtrace(0x13U);
    if (!(gl_state & 1U)) return 2U;
    m[0] = GL_OPEN | (GL_LCID << 16); m[1] = 13U;
    m[2] = 0x5F6D7072U; m[3] = 0x75716572U; m[4] = 0x73747365U; m[5] = 0U;   /* "rpm_requests\0" */
    h0 = rd(g_tx.head);
    tx_words((const uint32_t *)m, 6U);
    gl_trace_rb[3] = rd(g_tx.fifo + h0); gl_trace_rb[4] = rd(g_tx.fifo + fifo_wrap(h0 + 8U));
    glink_poll(6U, 1000000U);
    gtrace(0x14U);
    if (!(gl_state & 2U)) return 3U;
    m[0] = GL_TX_DATA | (GL_LCID << 16); m[1] = 0U; m[2] = 52U; m[3] = 0U;
    m[4] = 0x00716572U; m[5] = 44U;
    m[6] = 0x41U; m[7] = 0U; m[8] = 0x616f646cU; m[9] = ldo; m[10] = 24U;
    m[11] = 0x6e657773U; m[12] = 4U; m[13] = 1U;
    m[14] = 0x00007675U; m[15] = 4U; m[16] = microvolts;
    tx_words((const uint32_t *)m, 17U);
    glink_poll(8U, 500000U);
    gtrace(0x15U);
    return (gl_state & 8U) ? 5U : 4U;
}

/* ---- Debug log: one 4 KiB block of DedicatedDump.sys on the Data partition (sda19).
 * Data = 12986366 blocks of 4 KiB; the file starts at LCN 404156 and is all zeros.
 * Read back from TWRP: dd if=/dev/block/sda19 bs=4096 skip=404156 count=1 ---- */
#define LOG_LBA        404156U
#define DATA_BLOCKS    12986366U

static EXT uint32_t write_log(const uint8_t *bs, const uint32_t *words, uint32_t n) {
    static const uint32_t bio_guid[4] EXT_RO = { 0x964e5b21U, 0x11d26459U, 0xa000398eU, 0x3b7269c9U };
    typedef uint32_t (*lhb_fn)(uint32_t, const void *, void *, uint32_t *, void ***);
    typedef uint32_t (*hp_fn)(void *, const void *, void **);
    typedef uint32_t (*ap_fn)(uint32_t, uint32_t, uint32_t, uint64_t *);
    typedef uint32_t (*rw_fn)(void *, uint32_t, uint64_t, uint32_t, void *);
    typedef uint32_t (*fl_fn)(void *);
    lhb_fn lhb = *(lhb_fn *)(bs + 0xA8U);
    hp_fn hp = *(hp_fn *)(bs + 0x58U);
    ap_fn ap = *(ap_fn *)(bs + 0x20U);
    uint32_t count = 0;
    void **handles = 0;
    if (lhb(2U /* ByProtocol */, bio_guid, 0, &count, &handles) != 0U || !handles) return 1U;
    uint64_t page = 0;
    if (ap(0U, 4U /* BootServicesData */, 1U, &page) != 0U) return 2U;
    uint32_t *buf = (uint32_t *)(uintptr_t)page;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t *bio = 0;
        if (hp(handles[i], bio_guid, (void **)&bio) != 0U || !bio) continue;
        uint8_t *media = *(uint8_t **)(bio + 8U);
        if (!media || media[6] != 1U) continue;                       /* LogicalPartition */
        if (*(uint32_t *)(media + 12U) != 4096U) continue;            /* BlockSize */
        uint64_t last = *(uint64_t *)(media + 24U);
        if (last + 1U != DATA_BLOCKS) continue;
        uint32_t mid = *(uint32_t *)media;
        rw_fn rdb = *(rw_fn *)(bio + 16U), wrb = *(rw_fn *)(bio + 20U);
        fl_fn fl = *(fl_fn *)(bio + 24U);
        if (rdb(bio, mid, LOG_LBA, 4096U, buf) != 0U) return 3U;
        if (buf[0] != 0x4C33504FU) {                                   /* not our previous log */
            for (uint32_t k = 0; k < 1024U; ++k) {
                if (buf[k] != 0U) return 4U;                               /* must be all zeros */
            }
        }
        for (uint32_t k = 0; k < 1024U; ++k) buf[k] = (k < n) ? words[k] : 0U;
        if (wrb(bio, mid, LOG_LBA, 4096U, buf) != 0U) return 5U;
        fl(bio);
        for (uint32_t k = 0; k < 1024U; ++k) buf[k] = 0xDEADBEEFU;
        if (rdb(bio, mid, LOG_LBA, 4096U, buf) != 0U) return 7U;
        for (uint32_t k = 0; k < 8U; ++k) {
            if (buf[k] != ((k < n) ? words[k] : 0U)) return 8U;            /* read-back mismatch */
        }
        return 0U;
    }
    return 6U;
}

/* ---- QUP I2C (V1 tags, FIFO mode, polling) ---- */
static uint32_t qup_err EXT_RW = 0;

static EXT int qup_state(uint32_t s) {
    if (wait_bits(QUP_BASE + QUP_STATE, QUP_STATE_VALID, QUP_STATE_VALID, 10000U) != 0) {
        return -1;
    }
    wr(QUP_BASE + QUP_STATE, s);
    return wait_bits(QUP_BASE + QUP_STATE, QUP_STATE_VALID | 3U, QUP_STATE_VALID | s, 10000U);
}

static EXT int qup_init(void) {
    wr(QUP_BASE + QUP_SW_RESET, 1U);
    if (wait_bits(QUP_BASE + QUP_STATE, QUP_STATE_VALID, QUP_STATE_VALID, 10000U) != 0) {
        return -1;
    }
    wr(QUP_BASE + QUP_CONFIG, (2U << 8) | 15U);        /* I2C mini core, N=15 */
    wr(QUP_BASE + QUP_IO_MODE, QUP_REPACK_EN);
    wr(QUP_BASE + QUP_OPERATIONAL_MASK, 0U);
    wr(QUP_BASE + QUP_ERROR_FLAGS_EN, 0U);
    wr(QUP_BASE + QUP_I2C_MASTER_GEN, 0U);             /* V1 tags */
    wr(QUP_BASE + QUP_I2C_CLK_CTL, (3U << 8) | 93U);   /* 19.2 MHz -> 100 kHz */
    return 0;
}

static EXT int qup_finish(void) {
    if (wait_bits(QUP_BASE + QUP_OPERATIONAL, OUT_NOT_EMPTY, 0U, 50000U) != 0) {
        qup_err = 0xF1000000U | (rd(QUP_BASE + QUP_I2C_STATUS) & 0xFFFFFFU);
        return -1;
    }
    udelay(300U);
    uint32_t st = rd(QUP_BASE + QUP_I2C_STATUS);
    if (st & I2C_STATUS_ERRMASK) {
        qup_err = st;
        return -2;
    }
    return 0;
}

static EXT int i2c_write(const uint8_t *buf, uint32_t len) {
    if (qup_state(0U) != 0) { qup_err = 0xF0000001U; return -1; }
    wr(QUP_BASE + QUP_IO_MODE, QUP_REPACK_EN);
    wr(QUP_BASE + QUP_MX_WRITE_CNT, len + 1U);
    if (qup_state(QUP_RUN) != 0 || qup_state(QUP_PAUSE) != 0) { qup_err = 0xF0000002U; return -1; }
    uint32_t words[8];
    uint32_t n = 0;
    words[n++] = TAG_START | (TS_ADDR << 1);
    for (uint32_t i = 0; i < len; ++i) {
        words[n++] = ((i + 1U == len) ? TAG_STOP : TAG_DATA) | buf[i];
    }
    for (uint32_t i = 0; i < n; i += 2U) {
        uint32_t v = words[i] | ((i + 1U < n) ? (words[i + 1U] << 16) : 0U);
        wr(QUP_BASE + QUP_OUT_FIFO, v);
    }
    if (qup_state(QUP_RUN) != 0) { qup_err = 0xF0000003U; return -1; }
    return qup_finish();
}

static EXT int i2c_read(uint8_t *buf, uint32_t len) {
    if (qup_state(0U) != 0) { qup_err = 0xF0000011U; return -1; }
    wr(QUP_BASE + QUP_IO_MODE, QUP_REPACK_EN);
    wr(QUP_BASE + QUP_MX_READ_CNT, len);
    if (qup_state(QUP_RUN) != 0 || qup_state(QUP_PAUSE) != 0) { qup_err = 0xF0000012U; return -1; }
    wr(QUP_BASE + QUP_OUT_FIFO, ((TAG_REC | len) << 16) | TAG_START | (TS_ADDR << 1) | 1U);
    if (qup_state(QUP_RUN) != 0) { qup_err = 0xF0000013U; return -1; }
    uint32_t pos = 0, v = 0;
    uint64_t end = ticks() + 19U * 50000U;
    while (pos < len) {
        if ((pos & 1U) == 0U) {
            while ((rd(QUP_BASE + QUP_OPERATIONAL) & IN_NOT_EMPTY) == 0U) {
                if (ticks() > end || (rd(QUP_BASE + QUP_I2C_STATUS) & I2C_STATUS_ERRMASK)) {
                    qup_err = rd(QUP_BASE + QUP_I2C_STATUS);
                    return -1;
                }
            }
            v = rd(QUP_BASE + QUP_IN_FIFO);
            buf[pos++] = (uint8_t)v;
        } else {
            buf[pos++] = (uint8_t)(v >> 16);
        }
    }
    return 0;
}

static EXT int rmi_read(uint8_t reg, uint8_t *buf, uint32_t len) {
    if (i2c_write(&reg, 1U) != 0) {
        return -1;
    }
    return i2c_read(buf, len);
}

static EXT uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* labels */
static const char L_AHBV[] EXT_RO = "VOTE52004=";
static const char L_AHB[]  EXT_RO = "AHBCBCR=";
static const char L_Q5[]   EXT_RO = "QUP5CBCR=";
static const char L_Q6[]   EXT_RO = "QUP6CBCR=";
static const char L_RCG[]  EXT_RO = "Q6RCG=";
static const char L_G87[]  EXT_RO = "GPIO87=";
static const char L_G49[]  EXT_RO = "GPIO49=";
static const char L_G89[]  EXT_RO = "GPIO89=";
static const char L_G125[] EXT_RO = "GPIO125=";
static const char L_L22A[] EXT_RO = "L22 APID=";
static const char L_L22E[] EXT_RO = "L22 EN/ST=";
static const char L_L22O[] EXT_RO = "L22 OWNER=";
static const char L_Q6B[]  EXT_RO = "QUP6 ON=";
static const char L_HWV[]  EXT_RO = "QUP HWVER=";
static const char L_PAGE[] EXT_RO = "PAGESEL=";
static const char L_ERR[]  EXT_RO = "I2C ERR=";
static const char L_PDT[]  EXT_RO = "PDT ";
static const char L_PID0[] EXT_RO = "PRODID=";
static const char L_PID1[] EXT_RO = "PRODID+4=";
static const char L_DONE[] EXT_RO = "TOUCH PROBE S3320";

static uint32_t ti[96] EXT_RW;      /* touch I2C record */
static uint32_t tn EXT_RW;
#define TREC(v) do { if (tn < 96U) ti[tn++] = (uint32_t)(v); } while (0)

#if defined(OP3_TOUCHKEY_PROBE) || defined(OP3_TOUCHKEY_ENABLE)
/* Separate S1302 below the display. Use the DT clock binding for the key bus. */
static EXT int op3_touchkey_prepare(const uint8_t *bs) {
    const uint32_t clock_branch = GCC_BASE + 0x28008U;
    const uint32_t clock_source = GCC_BASE + 0x28020U;
    const uint32_t supply = rpm_glink_ldo(bs, 13U, 2950000U);
    if (supply != 5U && supply != 6U) {
        return -1;
    }

    wr(GCC_BRANCH_VOTE, rd(GCC_BRANCH_VOTE) | (1U << 15));
    wr(clock_source + 4U, 0U);
    wr(clock_source, rd(clock_source) | 1U);
    if (wait_bits(clock_source, 1U, 0U, 10000U) != 0) {
        return -2;
    }
    wr(clock_branch, rd(clock_branch) | 1U);
    if (wait_bits(clock_branch, 1U << 31, 0U, 10000U) != 0) {
        return -2;
    }

    /* I2C mux 3 with external pull-ups. IRQ is an input. Start reset low. */
    wr(TLMM_CFG(6), (7U << 6) | (3U << 2));
    wr(TLMM_CFG(7), (7U << 6) | (3U << 2));
    wr(TLMM_CFG(132), (7U << 6) | 3U);
    wr(TLMM_IO(76), 0U);
    wr(TLMM_CFG(76), (1U << 9) | (7U << 6) | 3U);
    udelay(10000U);
    wr(TLMM_IO(76), 2U);
    udelay(170000U);
    return 0;
}
#endif

#ifdef OP3_TOUCHKEY_PROBE
static EXT void op3_touchkey_probe(const uint8_t *bs) __attribute__((noreturn));
static EXT void op3_touchkey_probe(const uint8_t *bs) {
    const int prepared = op3_touchkey_prepare(bs);
    if (prepared == -1) {
        op3_boot_trace_reboot(20U);
    }
    if (prepared != 0 || qup_init() != 0) {
        op3_boot_trace_reboot(30U);
    }

    const uint8_t page0[2] = { 0xFFU, 0x00U };
    const uint8_t page2[2] = { 0xFFU, 0x02U };
    uint8_t entry[6];
    if (i2c_write(page0, 2U) != 0 || rmi_read(0xE3U, entry, sizeof(entry)) != 0
            || entry[5] != 0x01U) {
        op3_boot_trace_reboot(40U);
    }
    uint8_t product[10];
    if (rmi_read((uint8_t)(entry[0] + 11U), product, sizeof(product)) != 0) {
        op3_boot_trace_reboot(40U);
    }

    uint8_t keys;
    if (i2c_write(page2, 2U) != 0 || rmi_read(0x00U, &keys, 1U) != 0
            || i2c_write(page0, 2U) != 0) {
        op3_boot_trace_reboot(50U);
    }

    static const char title[] EXT_RO = "S1302 TOUCH KEYS";
    static const char key_label[] EXT_RO = "KEY MASK=";
    op3_trace_screen_begin();
    op3_trace_line(0U, title, 0U);
    op3_trace_line(1U, L_PID0, be32(product));
    op3_trace_line(2U, key_label, keys & 7U);
    op3_trace_screen_end(3U);
    op3_boot_trace_reboot(60U);
}
#endif

EXT void op3_touch_probe(const uint8_t *bs) {
#ifdef OP3_TOUCHKEY_CALIBRATE
    op3_boot_trace_reboot(20U);
#endif
#ifdef OP3_TOUCHKEY_PROBE
    op3_touchkey_probe(bs);
#endif
    uint32_t row = 0;
    uint32_t code = 0, l22on = 0, en = 0, vreg_state = 0, log_status = 0, pre_status = 0;
    op3_trace_screen_begin();
    op3_trace_line(row++, L_DONE, 0x5332U);
    op3_trace_line(row++, L_AHBV, rd(GCC_BRANCH_VOTE));
    op3_trace_line(row++, L_AHB, rd(GCC_BLSP2_AHB_CBCR));
    op3_trace_line(row++, L_Q5, rd(GCC_QUP5_I2C_CBCR));
    op3_trace_line(row++, L_Q6, rd(GCC_QUP6_I2C_CBCR));
    op3_trace_line(row++, L_RCG, rd(GCC_QUP6_I2C_CMD_RCGR + 4U));
    op3_trace_line(row++, L_G87, rd(TLMM_CFG(87)));
    op3_trace_line(row++, L_G49, (rd(TLMM_CFG(49)) << 8) | rd(TLMM_IO(49)));
    op3_trace_line(row++, L_G89, (rd(TLMM_CFG(89)) << 8) | rd(TLMM_IO(89)));
    op3_trace_line(row++, L_G125, (rd(TLMM_CFG(125)) << 8) | rd(TLMM_IO(125)));

    int32_t apid = spmi_apid(0x155U);                 /* SID 1, periph 0x55 = LDO22 */
    op3_trace_line(row++, L_L22A, (uint32_t)apid);
    if (apid >= 0) {
        en = spmi_read((uint32_t)apid, 0x46U);
        l22on = (en < 0x100U && (en & 0x80U)) ? 1U : 0U;
        op3_trace_line(row++, L_L22E, (en << 16) | spmi_read((uint32_t)apid, 0x08U));
        op3_trace_line(row++, L_L22O, rd(SPMI_CNFG + 0x700U + 4U * (uint32_t)apid));
    }
    op3_trace_screen_end(row);

    /* LDO22 on through our own RPM glink client (HP UEFI NPA/RPM never comes up;
     * direct SPMI writes and PmicDxe VregControl hung the phone). */
    {
        static uint32_t pre[4] EXT_RW;
        pre[0] = 0x4C33504FU; pre[1] = 0x3045524FU; pre[2] = (uint32_t)ticks(); pre[3] = 0x50524531U;
        pre_status = write_log(bs, pre, 4U);
    }
    vreg_state = rpm_glink_ldo(bs, 22U, 3000000U);
    udelay(50000U);
    if (apid >= 0) {
        en = spmi_read((uint32_t)apid, 0x46U);
        l22on = (en < 0x100U && (en & 0x80U)) ? 1U : 0U;
    }

#ifdef OP3_TOUCH_VREG_ONLY
    /* Split test: report the PMIC result and reset before touching I2C/pins. */
    /* 20 + 10*stage (1 TOC bad, 2 no version, 3 open incomplete, 4 no reply, 5 reply) + 5 if LDO22 on */
    {
        static uint32_t lw[1024] EXT_RW;
        uint32_t n = 0;
        lw[n++] = 0x4C33504FU;            /* "OP3L" */
        lw[n++] = 0x3230474FU;            /* "OG02" */
        lw[n++] = (uint32_t)ticks();       /* run stamp */
        lw[n++] = vreg_state; lw[n++] = gl_state; lw[n++] = l22on; lw[n++] = en;
        lw[n++] = gl_toc; lw[n++] = gl_rekicks;
        lw[n++] = g_tx.tail; lw[n++] = g_tx.head; lw[n++] = g_tx.fifo; lw[n++] = g_tx.len;
        lw[n++] = g_rx.tail; lw[n++] = g_rx.head; lw[n++] = g_rx.fifo; lw[n++] = g_rx.len;
        if (g_tx.len) { lw[n++] = rd(g_tx.tail); lw[n++] = rd(g_tx.head); } else { n += 2U; }
        if (g_rx.len) { lw[n++] = rd(g_rx.tail); lw[n++] = rd(g_rx.head); } else { n += 2U; }
        if (gl_toc) { for (uint32_t i = 0; i < 16U; ++i) lw[n++] = rd(gl_toc + 4U * i); } else { n += 16U; }
        for (uint32_t i = 0; i < 32U; ++i) lw[n++] = gl_trace[i];
        for (uint32_t i = 0; i < 8U; ++i) lw[n++] = gl_trace_rb[i];
        lw[n++] = gl_nlog;
        for (uint32_t i = 0; i < 2U * gl_nlog; ++i) lw[n++] = gl_log[i];
        n = (n + 63U) & ~63U;
        if (g_rx.len) { for (uint32_t i = 0; i < 128U && n < 1024U; ++i) lw[n++] = rd(g_rx.fifo + 4U * i); }
        if (g_tx.len) { for (uint32_t i = 0; i < 254U && n < 1024U; ++i) lw[n++] = rd(g_tx.fifo + 4U * i); }
        log_status = write_log(bs, lw, n);
    }
#ifdef OP3_TOUCH_GLINK_BITS
    /* 20 s + 10 s * pre-log status + 90 s * (final log failed) */
    op3_boot_trace_reboot(20U + 10U*pre_status + (log_status ? 90U : 0U));
#endif
    op3_boot_trace_reboot(20U + 10U*vreg_state + 5U*l22on);
#endif

    /* clocks: BLSP2 AHB vote, QUP6 I2C apps clock from XO */
    wr(GCC_BRANCH_VOTE, rd(GCC_BRANCH_VOTE) | (1U << 15));
    wr(GCC_QUP6_I2C_CMD_RCGR + 4U, 0U);               /* CFG: src XO, div bypass */
    wr(GCC_QUP6_I2C_CMD_RCGR, rd(GCC_QUP6_I2C_CMD_RCGR) | 1U);
    wait_bits(GCC_QUP6_I2C_CMD_RCGR, 1U, 0U, 10000U);
    wr(GCC_QUP6_I2C_CBCR, rd(GCC_QUP6_I2C_CBCR) | 1U);
    udelay(1000U);
    op3_trace_line(row++, L_Q6B, rd(GCC_QUP6_I2C_CBCR));

    /* pins: I2C func 3 pull-up 2 mA; 1V8 enable and reset as outputs */
    wr(TLMM_CFG(87), (3U << 2) | 3U);
    wr(TLMM_CFG(88), (3U << 2) | 3U);
    wr(TLMM_CFG(125), 3U);                            /* input, pull-up */
    wr(TLMM_CFG(49), (1U << 9) | (7U << 6));
    wr(TLMM_CFG(89), (1U << 9) | (7U << 6));
    wr(TLMM_IO(89), 0U);
    wr(TLMM_IO(49), 2U);                              /* 1V8 on */
    udelay(10000U);
    wr(TLMM_IO(89), 2U);                              /* release reset */
    udelay(200000U);                                  /* RMI4 boot ~100 ms */

    op3_trace_line(row++, L_HWV, rd(QUP_BASE + QUP_HW_VERSION));
    TREC(0xA1000000U); TREC(rd(QUP_BASE + QUP_HW_VERSION)); TREC(rd(GCC_QUP6_I2C_CBCR));
    TREC(rd(TLMM_CFG(87))); TREC(rd(TLMM_IO(49))); TREC(rd(TLMM_IO(89))); TREC(rd(TLMM_IO(125)));
    code = 1;
    if (qup_init() != 0) {
        op3_trace_line(row++, L_ERR, 0xF00000FFU);
        goto out;
    }
    {
        uint8_t sel[2] = { 0xFFU, 0x00U };
        int r = i2c_write(sel, 2U);
        op3_trace_line(row++, L_PAGE, (uint32_t)r);
        TREC(0xA2000000U | ((uint32_t)r & 0xFFFFU)); TREC(qup_err);
        code = 2;
        if (r != 0) {
            op3_trace_line(row++, L_ERR, qup_err);
            goto out;
        }
        uint32_t f01_query = 0, f01_data = 0, f12_query = 0, f12_ctrl = 0, f12_data = 0;
        code = 3;
        for (uint32_t e = 0xE9U; e >= 0x0AU && row < 40U; e -= 6U) {
            uint8_t ent[6];
            if (rmi_read((uint8_t)e, ent, 6U) != 0) {
                op3_trace_line(row++, L_ERR, qup_err);
                TREC(0xA3000000U | e); TREC(qup_err);
                break;
            }
            TREC(0xA4000000U | e);
            TREC((uint32_t)ent[0] | ((uint32_t)ent[1] << 8) | ((uint32_t)ent[2] << 16) | ((uint32_t)ent[3] << 24));
            TREC((uint32_t)ent[4] | ((uint32_t)ent[5] << 8));
            if (code == 3U) {
                code = 4;
            }
            op3_trace_line(row++, L_PDT, (ent[5] << 24) | (ent[3] << 16) | (ent[2] << 8) | ent[0]);
            if (ent[5] == 0U || ent[5] == 0xFFU) {
                break;
            }
            if (ent[5] == 0x01U) {
                f01_query = ent[0];
                f01_data = ent[3];
            } else if (ent[5] == 0x12U) {
                f12_query = ent[0];
                f12_ctrl = ent[2];
                f12_data = ent[3];
            }
        }
        if (f01_query) {
            uint8_t pid[12];
            for (uint32_t k = 0; k < 12U; ++k) pid[k] = 0U;
            code = 5;
            if (rmi_read((uint8_t)(f01_query + 11U), pid, 10U) == 0) {
                code = 6;
                TREC(0xA6000000U); TREC(be32(pid)); TREC(be32(pid + 4)); TREC(be32(pid + 8));
                op3_trace_line(row++, L_PID0, be32(pid));
                op3_trace_line(row++, L_PID1, be32(pid + 4));
            } else {
                op3_trace_line(row++, L_ERR, qup_err);
            }
            if (f01_data) {
                uint8_t st[2] = { 0, 0 };
                if (rmi_read((uint8_t)f01_data, st, 2U) == 0) {
                    udelay(2000U);
                    TREC(0xA7000000U | ((uint32_t)st[0] << 8) | st[1]);
                    TREC(rd(TLMM_IO(125)));
                }
            }
        }
        if (f12_query && f12_ctrl) {
            uint8_t q[16];
            if (rmi_read((uint8_t)f12_query, q, 16U) == 0) {
                TREC(0xA8000000U | f12_query);
                for (uint32_t k = 0; k < 16U; k += 4U) {
                    TREC((uint32_t)q[k] | ((uint32_t)q[k+1] << 8) | ((uint32_t)q[k+2] << 16) | ((uint32_t)q[k+3] << 24));
                }
            }
            /* Read F12_2D_QUERY5 (control presence bitmask, up to 6 bytes) to locate CTRL8 (sensor max X/Y) */
            uint8_t q5[6];
            if (rmi_read((uint8_t)(f12_query + 5U), q5, 6U) == 0) {
                uint32_t mask = q5[1];
                uint32_t off8 = 0;
                for (uint32_t b = 0; b < 8U; ++b) {
                    if (mask & (1U << b)) ++off8;
                }
                if (q5[2] & 1U) { /* bit 8 present -> CTRL8 exists */
                    uint8_t c8[16];
                    if (rmi_read((uint8_t)(f12_ctrl + off8), c8, 16U) == 0) {
                        TREC(0xA9000000U | ((f12_ctrl + off8) << 8) | q5[1]);
                        for (uint32_t k = 0; k < 16U; k += 4U) {
                            TREC((uint32_t)c8[k] | ((uint32_t)c8[k+1] << 8) | ((uint32_t)c8[k+2] << 16) | ((uint32_t)c8[k+3] << 24));
                        }
                    }
                }
            }
            /* Read F12_2D_QUERY8 (data presence bitmask) and first 16 bytes of F12_Data */
            uint8_t q8[4];
            if (rmi_read((uint8_t)(f12_query + 8U), q8, 4U) == 0) {
                TREC(0xAA000000U | ((uint32_t)q8[0] << 16) | ((uint32_t)q8[1] << 8) | q8[2]);
            }
            if (f12_data) {
                uint8_t d1[16];
                if (rmi_read((uint8_t)f12_data, d1, 16U) == 0) {
                    TREC(0xAB000000U | f12_data);
                    for (uint32_t k = 0; k < 16U; k += 4U) {
                        TREC((uint32_t)d1[k] | ((uint32_t)d1[k+1] << 8) | ((uint32_t)d1[k+2] << 16) | ((uint32_t)d1[k+3] << 24));
                    }
                }
            }
        }
    }
out:
    op3_trace_screen_end(row);
    /* USB timing channel (return to fastboot = ~14.3 s + delay):
     *   protocol missing: 15 s;  otherwise 20 s + 10 s * code + 5 s if VregControl succeeded.
     * code 1 QUP init failed, 2 page-select write failed, 3 PDT read failed,
     * 4 PDT read but no F01, 5 F01 found but product-ID read failed, 6 product ID read. */
    {
        static uint32_t fw[128] EXT_RW;
        uint32_t n = 0;
        fw[n++] = 0x4C33504FU; fw[n++] = 0x3330474FU;      /* "OP3L" "OG03" */
        fw[n++] = (uint32_t)ticks();
        fw[n++] = vreg_state; fw[n++] = l22on; fw[n++] = en; fw[n++] = code; fw[n++] = gl_state;
        fw[n++] = tn;
        for (uint32_t i = 0; i < tn; ++i) fw[n++] = ti[i];
        log_status = write_log(bs, fw, n);
    }
    /* 20 s + 10 s * code (1 QUP init, 2 page select failed, 3 PDT read failed, 4 no F01,
     * 5 product-ID read failed, 6 product ID read) + 90 s if the log write failed */
    op3_boot_trace_reboot(20U + 10U*code + (log_status ? 90U : 0U));
}

/* Normal-boot hardware bringup (no reboot, no screen/disk writes):
 * powers LDO22 via RPM glink, enables BLSP2 QUP6 clock, configures S3718AR pins,
 * releases reset, and enables F01 configured mode + F12 touch IRQ before Windows. */
EXT void op3_touch_hw_init(const uint8_t *bs) {
    /* 1. Power LDO22 (3.0 V) via LK's open RPM glink session; skip if no RPM TOC (e.g. emulator). */
    if (glink_toc() != 0) {
        return;
    }
    (void)rpm_glink_ldo(bs, 22U, 3000000U);
    udelay(30000U);

    /* 2. Enable BLSP2 AHB clock vote and QUP6 I2C XO clock. */
    wr(GCC_BRANCH_VOTE, rd(GCC_BRANCH_VOTE) | (1U << 15));
    wr(GCC_QUP6_I2C_CMD_RCGR + 4U, 0U);
    wr(GCC_QUP6_I2C_CMD_RCGR, rd(GCC_QUP6_I2C_CMD_RCGR) | 1U);
    wait_bits(GCC_QUP6_I2C_CMD_RCGR, 1U, 0U, 10000U);
    wr(GCC_QUP6_I2C_CBCR, rd(GCC_QUP6_I2C_CBCR) | 1U);
    udelay(1000U);

    /* 3. Configure I2C pins (GPIO87/88 func 3), IRQ (GPIO125 in pull-up), 1V8 (GPIO49), RST (GPIO89). */
    wr(TLMM_CFG(87), (3U << 2) | 3U);
    wr(TLMM_CFG(88), (3U << 2) | 3U);
    wr(TLMM_CFG(125), 3U);
    wr(TLMM_CFG(49), (1U << 9) | (7U << 6));
    wr(TLMM_CFG(89), (1U << 9) | (7U << 6));
    wr(TLMM_IO(89), 0U);
    wr(TLMM_IO(49), 2U);
    udelay(10000U);
    wr(TLMM_IO(89), 2U);
    udelay(150000U);

    /* 4. Pre-initialize QUP6 and S3718AR (page 0, F01 configured + F12 IRQ enabled, clear reset IRQ). */
    if (qup_init() == 0) {
        uint8_t sel[2] = { 0xFFU, 0x00U };
        if (i2c_write(sel, 2U) == 0) {
            uint8_t c0[2] = { 0x0EU, 0x80U };
            uint8_t c1[2] = { 0x0FU, 0x04U };
            uint8_t st[2];
            (void)i2c_write(c0, 2U);
            (void)i2c_write(c1, 2U);
            (void)rmi_read(0x06U, st, 2U);
        }
    }

#ifdef OP3_TOUCHKEY_ENABLE
    (void)op3_touchkey_prepare(bs);
    /* Power and reset FPC1020 center Home sensor (GPIO14 1V8_EN, GPIO86 RST, GPIO95 IRQ in). */
    wr(TLMM_CFG(14), (1U << 9) | (3U << 6));
    wr(TLMM_CFG(86), (1U << 9) | (3U << 6));
    wr(TLMM_CFG(95), 1U);
    wr(TLMM_IO(14), 0U);
    udelay(3000U);
    wr(TLMM_IO(14), 2U);
    udelay(3000U);
    wr(TLMM_IO(86), 2U);
    udelay(3000U);
    wr(TLMM_IO(86), 0U);
    udelay(3000U);
    wr(TLMM_IO(86), 2U);
    udelay(3000U);
#endif

#ifdef OP3_GPU_ENABLE
    /* 5. Power pmi8994_s2 (VDD_GFX, SPMI SID 3 periph 0x17, FTS2p5 type=0x1C sub=0x09)
     *    at 825 mV (Range 0: 80 mV + 149 * 5 mV = 825 mV = 0x95) when APPS (EE 0) owns it.
     *    Required while OP3_PEP_NO_GFX_CPR omits qcpep's /vdd/gfx CPR controller. */
    {
        int32_t gfx_apid = spmi_apid(0x317U);
        if (gfx_apid >= 0) {
            uint32_t owner = rd(SPMI_CNFG + 0x700U + 4U * (uint32_t)gfx_apid) & 7U;
            uint32_t ptype = spmi_read((uint32_t)gfx_apid, 0x04U);
            uint32_t psub  = spmi_read((uint32_t)gfx_apid, 0x05U);
            if (owner == 0U && ptype == 0x1CU && psub == 0x09U) {
                (void)spmi_write((uint32_t)gfx_apid, 0x40U, 0x00U); /* Range 0 */
                (void)spmi_write((uint32_t)gfx_apid, 0x41U, 0x95U); /* 825 mV */
                (void)spmi_write((uint32_t)gfx_apid, 0x46U, 0x80U); /* EN_CTL = ON */
                udelay(1000U);
            }
        }
    }
#endif
}
