#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "settings.h"

typedef struct {
    bool have_climate;
    float temperature_c;
    float humidity_pct;
    int64_t climate_age_s;
    int last_http_status;    /* 0 = never sent, -1 = transport error */
    int64_t last_sent_age_s; /* -1 = nothing accepted yet */
    bool pending;            /* something is waiting to be accepted by the hub */
    uint32_t sent_ok;
    uint32_t sent_failed;
} reporter_status_t;

/* Reads the sensors and tells the hub only what changed:
 *  - motion at once, both when it starts and when it stops, and again every
 *    MOTION_REPEAT_S while it lasts, so a rule's hold on a light keeps running;
 *  - temperature or humidity once either moves by CLIMATE_STEP, at most once
 *    every CLIMATE_MIN_INTERVAL_S;
 *  - everything every `heartbeat_s` even if nothing changed, so the hub can tell
 *    a quiet room from a dead sensor, and has the state again after a restart.
 * A push the hub did not accept is retried until it is. `on_accepted` runs
 * after every push the hub accepted; NULL for none. */
void reporter_start(const settings_t *s, QueueHandle_t motion, bool online, void (*on_accepted)(void));
void reporter_status(reporter_status_t *out);

/* Waits for a push in flight to finish, closes the kept connection and holds
 * further pushes, so another TLS session has the heap to itself. Readings that
 * change meanwhile go out after reporter_resume(). False on a timeout, or before
 * reporter_start(). */
bool reporter_pause(int timeout_ms);
void reporter_resume(void);
