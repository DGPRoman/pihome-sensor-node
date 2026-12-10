#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* When a reading should go to the hub. Pure: no ESP-IDF, so it is host-tested. */

#define POLICY_CLIMATE_STEP 0.5f
#define POLICY_CLIMATE_MIN_INTERVAL_S 60
#define POLICY_MOTION_REPEAT_S 30
#define POLICY_RETRY_FIRST_S 5
#define POLICY_RETRY_MAX_S 60

typedef struct {
    bool motion;
    bool have_climate;
    float temperature_c;
    float humidity_pct;
} reading_t;

/* What the hub last accepted, and when (seconds since boot). */
typedef struct {
    reading_t sent;
    bool sent_any;
    int64_t sent_at_s;
    int64_t climate_sent_at_s;
} policy_t;

/* Why `now` should go to the hub at `t`, or NULL if it need not. */
const char *policy_reason(const policy_t *p, const reading_t *now, int64_t t, uint32_t heartbeat_s);

/* Records that the hub accepted `r` at `t`. */
void policy_accepted(policy_t *p, const reading_t *r, int64_t t);

/* The backoff after a failure that followed a wait of `delay_s`. */
int policy_next_retry(int delay_s);

/* The JSON body for `r`; false if it does not fit. */
bool policy_body(const reading_t *r, char *out, size_t len);
