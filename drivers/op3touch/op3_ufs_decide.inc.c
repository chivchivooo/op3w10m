/* When to reset a UFS controller that does not answer after a user wake. No kernel calls: tested on
 * the PC (test/decide_test.c). Dead = clock back (UCRDY), link startup finished with an error (UCCS)
 * and interrupts off. A reset sent before the clock is back fails and costs seconds (Run 18). */
#define UFS_DEAD_LOOKS   2U      /* 20 ms apart: storufs would clear UCCS within 1 ms */
#define UFS_BLIND_MS     1500U   /* no answer, but not known dead either */
#define UFS_RETRY_MS     3000U
#define UFS_MAX_RESETS   3U      /* for one user wake */

typedef struct { ULONG since, looks, resets, reset_ms; } UFS_DECIDE;

static ULONG ufs_link_dead(ULONG is, ULONG ie, ULONG hcs) {
    return ie == 0U && (hcs & 9U) == 8U && (is & 0x400U) != 0U;
}

static void ufs_decide_wake(UFS_DECIDE *d, ULONG now) {
    d->since = now;
    d->looks = d->resets = 0U;
}

static void ufs_decide_reset_done(UFS_DECIDE *d, ULONG now) {
    d->resets++;
    d->reset_ms = now;
    d->looks = 0U;
}

static ULONG ufs_decide(UFS_DECIDE *d, ULONG now, ULONG dead) {
    d->looks = dead ? d->looks + 1U : 0U;
    if (d->resets >= UFS_MAX_RESETS) return 0U;
    if (d->resets != 0U) return now - d->reset_ms >= UFS_RETRY_MS;
    return d->looks >= UFS_DEAD_LOOKS || now - d->since >= UFS_BLIND_MS;
}
