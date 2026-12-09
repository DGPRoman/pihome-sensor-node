#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    char ssid[33];
    char password[65];
    char hub_url[128];   /* e.g. https://hub.example.net, no trailing slash */
    char api_key[96];    /* the hub's sensor key */
    char device_id[65];  /* must be listed in the hub's sensors.yaml */
    uint32_t heartbeat_s; /* longest silence: everything is re-sent this often */
} settings_t;

/* Reads the settings: NVS first, then what was built in from .env. A built-in
 * value that NVS does not have yet is saved there, so it outlives this build. */
esp_err_t settings_load(settings_t *out);
esp_err_t settings_set_str(const char *key, const char *value);
esp_err_t settings_set_u32(const char *key, uint32_t value);
/* Erases every saved setting. After a restart the device has only what the
 * running build was compiled with, which for a release image is nothing. */
esp_err_t settings_forget(void);
bool settings_ready(const settings_t *s);
