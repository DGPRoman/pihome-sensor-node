#include "settings.h"

#include <string.h>
#include <stdlib.h>
#include "env_config.h"
#include "nvs.h"

#define NS "settings"
/* .env values are the defaults; anything saved from the console overrides them. */
#define DEFAULT_DEVICE_ID (ENV_DEVICE_ID[0] ? ENV_DEVICE_ID : "sensor-node")

/* Overwrites `out` only when the key was saved; otherwise the .env default stays. */
static void get_str(nvs_handle_t h, const char *key, char *out, size_t len)
{
    char buf[128];
    size_t n = sizeof(buf);
    if (nvs_get_str(h, key, buf, &n) == ESP_OK) {
        strlcpy(out, buf, len);
    }
}

/* Saves a value built in from .env under `key`, unless NVS already has one.
 * Release images are built without a .env, so their built-in values are empty:
 * a device first flashed from a local .env must keep those values in NVS, or the
 * first over-the-air update would leave it without Wi-Fi, hub or key. */
static bool seed_str(nvs_handle_t h, const char *key, const char *value)
{
    size_t n = 0;
    if (!value[0] || nvs_get_str(h, key, NULL, &n) != ESP_ERR_NVS_NOT_FOUND) {
        return false;
    }
    return nvs_set_str(h, key, value) == ESP_OK;
}

static void seed_from_env(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    bool changed = false;
    changed |= seed_str(h, "ssid", ENV_WIFI_SSID);
    changed |= seed_str(h, "password", ENV_WIFI_PASSWORD);
    changed |= seed_str(h, "hub_url", ENV_HUB_URL);
    changed |= seed_str(h, "api_key", ENV_SENSOR_API_KEY);
    changed |= seed_str(h, "device_id", ENV_DEVICE_ID);
    uint32_t u;
    if (ENV_HEARTBEAT_S[0] && nvs_get_u32(h, "heartbeat_s", &u) == ESP_ERR_NVS_NOT_FOUND) {
        changed |= nvs_set_u32(h, "heartbeat_s", (uint32_t)atoi(ENV_HEARTBEAT_S)) == ESP_OK;
    }
    if (changed) {
        nvs_commit(h);
    }
    nvs_close(h);
}

esp_err_t settings_load(settings_t *out)
{
    memset(out, 0, sizeof(*out));
    strlcpy(out->ssid, ENV_WIFI_SSID, sizeof(out->ssid));
    strlcpy(out->password, ENV_WIFI_PASSWORD, sizeof(out->password));
    strlcpy(out->hub_url, ENV_HUB_URL, sizeof(out->hub_url));
    strlcpy(out->api_key, ENV_SENSOR_API_KEY, sizeof(out->api_key));
    strlcpy(out->device_id, DEFAULT_DEVICE_ID, sizeof(out->device_id));
    out->heartbeat_s = ENV_HEARTBEAT_S[0] ? (uint32_t)atoi(ENV_HEARTBEAT_S) : 300;

    /* Once per boot: `forget` followed by `status` must not put them back. */
    static bool seeded;
    if (!seeded) {
        seed_from_env();
        seeded = true;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK; /* nothing saved yet */
    }
    if (err != ESP_OK) {
        return err;
    }
    get_str(h, "ssid", out->ssid, sizeof(out->ssid));
    get_str(h, "password", out->password, sizeof(out->password));
    get_str(h, "hub_url", out->hub_url, sizeof(out->hub_url));
    get_str(h, "api_key", out->api_key, sizeof(out->api_key));
    get_str(h, "device_id", out->device_id, sizeof(out->device_id));
    nvs_get_u32(h, "heartbeat_s", &out->heartbeat_s);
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

esp_err_t settings_forget(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_erase_all(h);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    return err;
}
