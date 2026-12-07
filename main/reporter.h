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
    int last_http_status; /* 0 = never sent, -1 = transport error */
    uint32_t sent_ok;
    uint32_t sent_failed;
} reporter_status_t;

/* Reads the DHT11 on a timer, takes motion changes from `motion`, and pushes
 * both to the hub. With `online` false it only reads and logs. */
void reporter_start(const settings_t *s, QueueHandle_t motion, bool online);
void reporter_status(reporter_status_t *out);
