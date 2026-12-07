#include "settings.h"

#include <string.h>
#include "nvs.h"

#define NS "settings"
#define DEFAULT_DEVICE_ID "room-sensor"
#define DEFAULT_INTERVAL_S 60

static void get_str(nvs_handle_t h, const char *key, char *out, size_t len, const char *def)
{
    size_t n = len;
    if (nvs_get_str(h, key, out, &n) != ESP_OK) {
        strlcpy(out, def, len);
    }
}

esp_err_t settings_load(settings_t *out)
{
    memset(out, 0, sizeof(*out));
    strlcpy(out->device_id, DEFAULT_DEVICE_ID, sizeof(out->device_id));
    out->interval_s = DEFAULT_INTERVAL_S;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK; /* nothing saved yet */
    }
    if (err != ESP_OK) {
        return err;
    }
    get_str(h, "ssid", out->ssid, sizeof(out->ssid), "");
    get_str(h, "password", out->password, sizeof(out->password), "");
    get_str(h, "hub_url", out->hub_url, sizeof(out->hub_url), "");
    get_str(h, "api_key", out->api_key, sizeof(out->api_key), "");
    get_str(h, "device_id", out->device_id, sizeof(out->device_id), DEFAULT_DEVICE_ID);
    nvs_get_u32(h, "interval_s", &out->interval_s);
    nvs_close(h);
    return ESP_OK;
}

esp_err_t settings_set_str(const char *key, const char *value)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_str(h, key, value);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    return err;
}

esp_err_t settings_set_u32(const char *key, uint32_t value)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u32(h, key, value);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    return err;
}

bool settings_ready(const settings_t *s)
{
    return s->ssid[0] && s->hub_url[0] && s->api_key[0] && s->device_id[0];
}
