#pragma once
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/* Watches the PIR output and posts its debounced level (bool) to `out` on every
 * change. The first value posted is the level at start. `led_gpio` follows the
 * level, lit while motion is seen, so the sensor can be checked by walking past
 * it; -1 for no LED. */
void pir_start(int gpio, int led_gpio, QueueHandle_t out);

bool pir_level(void);
