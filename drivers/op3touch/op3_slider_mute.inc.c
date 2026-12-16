/*
 * op3_slider_mute.inc.c — Edge-only OnePlus 3 Alert Slider HID Consumer Mute (0x0C:0xE2)
 * state machine for op3touch.sys.
 *
 * Hardware position mapping (verified from OP3 DTB op3_dtb00.dts L6336-6364,
 * op3_stock_kernel.bin switch_dev_work, and live Run 121-130 telemetry):
 *   OP3_SLIDER_POS_MUTE   (1) = Top    (Silent)   : PM8994 GPIO 6 (PPID 0x00C5)
 *   OP3_SLIDER_POS_DND    (2) = Middle (Priority) : PM8994 GPIO 4 (PPID 0x00C3)
 *   OP3_SLIDER_POS_NORMAL (3) = Bottom (Ring/All) : PM8994 GPIO 5 (PPID 0x00C4)
 *
 * Edge-only behavioral guarantees:
 *   1. NEVER fires on boot: the first valid debounced committed slider position
 *      (1, 2, or 3) only primes last_valid_pos without queueing any HID report.
 *   2. Fires ONLY on live physical transitions INTO or OUT OF Silent
 *      (OP3_SLIDER_POS_MUTE == 1):
 *        - Priority (2) -> Silent (1) : queues 1 Consumer Mute (0xE2) press+release pulse
 *        - Ring     (3) -> Silent (1) : queues 1 Consumer Mute (0xE2) press+release pulse
 *        - Silent   (1) -> Priority(2): queues 1 Consumer Mute (0xE2) press+release pulse
 *        - Silent   (1) -> Ring    (3): queues 1 Consumer Mute (0xE2) press+release pulse
 *        - Priority (2) <-> Ring   (3): NO mute pulse
 *   3. Transient mid-slide (UNKNOWN=0) or UNCONFIGURED(4) samples are ignored and
 *      never corrupt last_valid_pos or trigger false pulses.
 *   4. Emitted via dedicated Consumer Control TLC (Usage Page 0x0C, Usage 0x01,
 *      Report ID 5, Usage 0xE2 Mute, 10 B matching REPORT_BYTES) so ACPI0011 volume
 *      buttons and Portable Device Control (0x01:0x0D) nav buttons are untouched.
 */

#ifndef OP3_SLIDER_MUTE_INC_C
#define OP3_SLIDER_MUTE_INC_C

#define OP3_SLIDER_MUTE_REPORT_ID        5U
#define OP3_SLIDER_MUTE_HOLD_100NS       600000ULL /* 60 ms press->release pulse (matches Home) */
#define OP3_SLIDER_MUTE_MAX_PENDING      4U

typedef struct {
    UCHAR           primed;          /* 1 after first valid debounced boot position observed */
    UCHAR           last_valid_pos;  /* 1=Silent, 2=Priority, 3=Ring */
    UCHAR           down;            /* current emitted HID Report ID 5 bit 0 state */
    UCHAR           retry;           /* 1 if previous HID report push hit ring backpressure */
    UCHAR           retry_val;       /* 0 or 1 value to retry */
    UCHAR           pad[3];
    volatile ULONG  pending_pulses;  /* queued edge-only mute press+release pulses */
    ULONGLONG       release_at;      /* 100ns timestamp to emit release report */
    ULONG           pulses_emitted;  /* completed mute pulse telemetry counter */
} OP3_SLIDER_MUTE_CTX;

static inline BOOLEAN op3_slider_pos_is_valid(UCHAR pos) {
    return (pos == OP3_SLIDER_POS_MUTE ||
            pos == OP3_SLIDER_POS_DND  ||
            pos == OP3_SLIDER_POS_NORMAL);
}

/* Pure edge detector called whenever op3_tristate_slider_tick() updates slider state.
 * Returns 1 iff a live physical transition into or out of Silent (OP3_SLIDER_POS_MUTE == 1)
 * occurred after boot priming; returns 0 on boot, invalid states, or Priority<->Ring moves. */
static inline BOOLEAN op3_slider_mute_on_pos(OP3_SLIDER_MUTE_CTX *m, UCHAR committed, UCHAR pos) {
    if (!m || !committed || !op3_slider_pos_is_valid(pos)) {
        return 0U;
    }
    if (!m->primed) {
        m->primed = 1U;
        m->last_valid_pos = pos;
        return 0U;
    }
    if (pos == m->last_valid_pos) {
        return 0U;
    }
    BOOLEAN was_silent = (m->last_valid_pos == OP3_SLIDER_POS_MUTE);
    BOOLEAN now_silent = (pos == OP3_SLIDER_POS_MUTE);
    m->last_valid_pos = pos;
    return (was_silent != now_silent) ? 1U : 0U;
}

/* Decide whether a Consumer Mute HID report (Report ID 5) should be emitted on this tick.
 * Call op3_slider_mute_commit() with the push result to advance timer/retry state cleanly. */
static inline BOOLEAN op3_slider_mute_next_report(OP3_SLIDER_MUTE_CTX *m, ULONGLONG now_100ns,
                                                  BOOLEAN has_pending, UCHAR *val_out) {
    if (!m || !val_out) return 0U;
    if (m->retry) {
        *val_out = m->retry_val;
        return 1U;
    }
    if (m->down) {
        if (m->release_at != 0ULL && now_100ns >= m->release_at) {
            *val_out = 0U;
            return 1U;
        }
        return 0U;
    }
    if (has_pending) {
        *val_out = 1U;
        return 1U;
    }
    return 0U;
}

/* Commit result of attempting to push Report ID 5 with `val` (1=press, 0=release).
 * Returns 1 when a full press+release pulse completes (for telemetry logging). */
static inline BOOLEAN op3_slider_mute_commit(OP3_SLIDER_MUTE_CTX *m, ULONGLONG now_100ns,
                                             UCHAR val, BOOLEAN pushed) {
    if (!m) return 0U;
    if (!pushed) {
        m->retry = 1U;
        m->retry_val = val;
        return 0U;
    }
    m->retry = 0U;
    if (val != 0U) {
        m->down = 1U;
        m->release_at = now_100ns + OP3_SLIDER_MUTE_HOLD_100NS;
        return 0U;
    }
    m->down = 0U;
    m->release_at = 0ULL;
    m->pulses_emitted++;
    return 1U;
}

#endif /* OP3_SLIDER_MUTE_INC_C */
