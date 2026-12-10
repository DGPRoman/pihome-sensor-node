#include "policy.h"

#include <math.h>
#include <stdio.h>

const char *policy_reason(const policy_t *p, const reading_t *now, int64_t t, uint32_t heartbeat_s)
{
    if (!p->sent_any) {
        return "first";
    }
    if (now->motion != p->sent.motion) {
        return "motion";
    }
    if (now->motion && t - p->sent_at_s >= POLICY_MOTION_REPEAT_S) {
        return "motion continues";
    }
    if (now->have_climate && t - p->climate_sent_at_s >= POLICY_CLIMATE_MIN_INTERVAL_S &&
        (!p->sent.have_climate || fabsf(now->temperature_c - p->sent.temperature_c) >= POLICY_CLIMATE_STEP ||
         fabsf(now->humidity_pct - p->sent.humidity_pct) >= POLICY_CLIMATE_STEP)) {
        return "climate";
    }
    if (t - p->sent_at_s >= (int64_t)heartbeat_s) {
        return "heartbeat";
    }
    return NULL;
}

void policy_accepted(policy_t *p, const reading_t *r, int64_t t)
{
    p->sent = *r;
    p->sent_any = true;
    p->sent_at_s = t;
    if (r->have_climate) {
        p->climate_sent_at_s = t;
    }
}

int policy_next_retry(int delay_s)
{
    return delay_s * 2 > POLICY_RETRY_MAX_S ? POLICY_RETRY_MAX_S : delay_s * 2;
}

bool policy_body(const reading_t *r, char *out, size_t len)
{
    int n;
    if (r->have_climate) {
        n = snprintf(out, len, "{\"motion\":%s,\"temperature\":%.1f,\"humidity\":%.1f}", r->motion ? "true" : "false",
                     (double)r->temperature_c, (double)r->humidity_pct);
    } else {
        n = snprintf(out, len, "{\"motion\":%s}", r->motion ? "true" : "false");
    }
    return n > 0 && (size_t)n < len;
}
