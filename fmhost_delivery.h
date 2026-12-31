/* FrameMaestro private 3270 delivery measurements. Caller holds the device
 * lock. No guest buffers, order data, input or terminal text enter this API. */
#ifndef FMHOST_DELIVERY_H
#define FMHOST_DELIVERY_H
#include <string.h>
#include <time.h>
#include <stdint.h>
#define FM_DELIVERY_LIMIT 64u
#define FM_DELIVERY_NS UINT64_C(30000000000)
typedef struct {
    char id[37];
    uint64_t start;
    unsigned writes, chained, held, sent, failed, skipped, finished;
} FM_DELIVERY;

static inline uint64_t fm_delivery_now(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + t.tv_nsec;
}

static inline int fm_delivery_live(const FM_DELIVERY *d, uint64_t now)
{
    return d->start && !d->finished && now >= d->start && now - d->start < FM_DELIVERY_NS;
}

static inline int fm_delivery_arm(FM_DELIVERY *d, const char *id, uint64_t now)
{
    if (!now || strlen(id) != 36 || fm_delivery_live(d, now)) return 0;
    memset(d, 0, sizeof(*d));
    memcpy(d->id, id, sizeof(d->id));
    d->start = now;
    return 1;
}

static inline int fm_delivery_begin(FM_DELIVERY *d, int chained, int held, uint64_t now)
{
    if (!fm_delivery_live(d, now)) return 0;
    if (d->writes == FM_DELIVERY_LIMIT) {
        if (d->skipped < UINT32_MAX) ++d->skipped;
        return 0;
    }
    ++d->writes;
    if (chained) ++d->chained;
    if (held) ++d->held;
    return !held;
}

static inline void fm_delivery_sent(FM_DELIVERY *d, uint64_t start, int ok)
{
    if (start && start == d->start && !d->finished) {
        if (ok) ++d->sent;
        else ++d->failed;
    }
}

static inline int fm_delivery_finish(FM_DELIVERY *d, const char *id, uint64_t now)
{
    if (!d->start || strcmp(id, d->id)) return 0;
    if (!d->finished) d->finished = fm_delivery_live(d, now) ? 1 : 2;
    return 1;
}
#endif
