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

esp_err_t settings_load(settings_t *out);
esp_err_t settings_set_str(const char *key, const char *value);
esp_err_t settings_set_u32(const char *key, uint32_t value);
/* Drops everything saved from the console, so the .env values apply again. */
esp_err_t settings_forget(void);
bool settings_ready(const settings_t *s);
