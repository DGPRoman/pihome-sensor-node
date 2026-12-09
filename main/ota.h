#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "settings.h"

typedef struct {
    const char *partition;   /* the slot this firmware runs from */
    bool on_probation;       /* a new image, not yet confirmed by an accepted report */
    int64_t rollback_in_s;   /* while on probation: seconds until it rolls back */
    int64_t last_check_age_s; /* -1 = no check yet */
    int64_t next_check_in_s;  /* -1 = none planned (not set up, or on probation) */
    char last_result[80];
} ota_status_t;

/* Updates pulled from the hub. Checks OTA_FIRST_CHECK_S after boot, then every
 * OTA_INTERVAL_S, each with some random delay so that many sensors do not all
 * ask at once:
 *
 *   GET {hub}/v1/sensors/firmware      200 {"version","project","sha256","size"}
 *                                      or 404 when nothing is offered
 *   GET {hub}/v1/sensors/firmware.bin  the image
 *
 * An image for this project in another version is written to the other app
 * slot, checked against the manifest's size and SHA-256, and booted.
 *
 * A new image boots on probation. ota_confirm() keeps it; if that has not
 * happened ROLLBACK_AFTER_S after boot, or the image resets first, the device
 * goes back to the firmware it ran before. */
void ota_start(const settings_t *s, bool online);

/* Called once the hub has accepted a report: this firmware works. */
void ota_confirm(void);

/* Checks for an update now rather than at the next planned time.
 * ESP_ERR_INVALID_STATE when the device is not set up or still on probation. */
esp_err_t ota_check_now(void);

void ota_status(ota_status_t *out);
