#include "reporter.h"

#include <stdio.h>
#include <string.h>
#include "board.h"
#include "dht11.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "net.h"
#include "pir.h"

static const char *TAG = "report";

static settings_t s_cfg;
static QueueHandle_t s_motion;
static bool s_online;
static char s_url[sizeof(((settings_t *)0)->hub_url) + sizeof(((settings_t *)0)->device_id) + 24];
static reporter_status_t s_status;
static int64_t s_climate_at_us;

static int post(const char *body)
{
    esp_http_client_config_t cfg = {
        .url = s_url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 8000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_header(c, "X-API-Key", s_cfg.api_key);
    esp_http_client_set_post_field(c, body, strlen(body));
    esp_err_t err = esp_http_client_perform(c);
    int status = err == ESP_OK ? esp_http_client_get_status_code(c) : -1;
    esp_http_client_cleanup(c);

    s_status.last_http_status = status;
    if (status == 202) {
        s_status.sent_ok++;
        ESP_LOGI(TAG, "sent %s", body);
    } else {
        s_status.sent_failed++;
        /* 401 = wrong key, 404 = device id not in the hub's sensors.yaml,
         * 422 = a value outside the hub's plausible range. */
        ESP_LOGW(TAG, "push failed: %s (status %d)", err == ESP_OK ? "hub refused" : esp_err_to_name(err), status);
    }
    return status;
}

static bool read_climate(void)
{
    float t, h;
    for (int attempt = 0; attempt < 3; attempt++) {
        esp_err_t err = dht11_read(BOARD_DHT11_GPIO, &t, &h);
        if (err == ESP_OK) {
            s_status.temperature_c = t;
            s_status.humidity_pct = h;
            s_status.have_climate = true;
            s_climate_at_us = esp_timer_get_time();
            ESP_LOGI(TAG, "dht11 %.1f C %.0f %%", t, h);
            return true;
        }
        ESP_LOGW(TAG, "dht11 read failed: %s", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    return false;
}

static void push_reading(bool motion, bool with_climate)
{
    if (!s_online || !net_connected()) {
        return;
    }
    char body[96];
    if (with_climate) {
        snprintf(body, sizeof(body), "{\"motion\":%s,\"temperature\":%.1f,\"humidity\":%.1f}",
                 motion ? "true" : "false", s_status.temperature_c, s_status.humidity_pct);
    } else {
        snprintf(body, sizeof(body), "{\"motion\":%s}", motion ? "true" : "false");
    }
    post(body);
}

static void reporter_task(void *arg)
{
    const TickType_t period = pdMS_TO_TICKS(s_cfg.interval_s * 1000);
    /* Give Wi-Fi a moment, or the first reading after boot is read but never sent. */
    if (s_online) {
        net_wait(20000);
    }
    TickType_t next = xTaskGetTickCount(); /* first climate push right away */

    for (;;) {
        TickType_t now = xTaskGetTickCount();
        TickType_t wait = (int32_t)(next - now) > 0 ? next - now : 0;
        bool motion;
        if (xQueueReceive(s_motion, &motion, wait) == pdTRUE) {
            /* Motion goes out at once: it is what switches a light. */
            push_reading(motion, false);
            continue;
        }
        next += period;
        bool ok = read_climate();
        push_reading(pir_level(), ok);
    }
}

void reporter_start(const settings_t *s, QueueHandle_t motion, bool online)
{
    s_cfg = *s;
    if (s_cfg.interval_s < 10) {
        s_cfg.interval_s = 10;
    }
    s_motion = motion;
    s_online = online;
    snprintf(s_url, sizeof(s_url), "%s/v1/sensors/%s/readings", s_cfg.hub_url, s_cfg.device_id);
    xTaskCreate(reporter_task, "report", 6144, NULL, 5, NULL);
}

void reporter_status(reporter_status_t *out)
{
    *out = s_status;
    out->climate_age_s = s_status.have_climate ? (esp_timer_get_time() - s_climate_at_us) / 1000000 : -1;
}
