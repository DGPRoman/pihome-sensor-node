#pragma once
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/* Watches the PIR output and posts its debounced level (bool) to `out` on every
 * change. The first value posted is the level at start. */
void pir_start(int gpio, QueueHandle_t out);

bool pir_level(void);
