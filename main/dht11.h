#pragma once
#include "esp_err.h"

/* Reads one DHT11 frame. The sensor needs at least a second between reads;
 * calling sooner returns stale data or a timeout. */
esp_err_t dht11_read(int gpio, float *temperature_c, float *humidity_pct);
