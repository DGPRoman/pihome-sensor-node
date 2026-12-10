#include "reporter.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "dht11.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "net.h"
#include "pir.h"

static const char *TAG = "report";

#define CLIMATE_READ_EVERY_S 10
#define CLIMATE_STEP 0.5f
#define CLIMATE_MIN_INTERVAL_S 60
#define MOTION_REPEAT_S 30
#define RETRY_FIRST_S 5
#define RETRY_MAX_S 60

typedef struct {
    bool motion;
    bool have_climate;
    float temperature_c;
    float humidity_pct;
} reading_t;

static settings_t s_cfg;
static QueueHandle_t s_motion;
static bool s_online;
static void (*s_on_accepted)(void);
static char s_url[sizeof(((settings_t *)0)->hub_url) + sizeof(((settings_t *)0)->device_id) + 24];
static reporter_status_t s_status;
static int64_t s_climate_at_us;
/* Guards s_status and the s_sent* fields, which the console reads. */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

/* What the hub last accepted, and when. */
static reading_t s_sent;
static bool s_sent_any;
static int64_t s_sent_at_us;
static int64_t s_climate_sent_at_us;

static int64_t now_s(void)
{
    return esp_timer_get_time() / 1000000;
}

/* One connection kept open between pushes. A fresh TLS handshake costs the
 * ESP32 3-4 s, which is how late a light would come on; reusing the connection
 * brings a push down to a fraction of a second. Dropped and rebuilt after any
 * failure, since the hub or a proxy may have closed it while it sat idle. */
static esp_http_client_handle_t s_client;
/* Held around every push, and by the OTA check for as long as it runs: the ESP32
 * has no PSRAM, and two TLS sessions at once may not fit in its heap. */
static SemaphoreHandle_t s_link;

static void drop_client(void)
{
    if (s_client) {
        esp_http_client_cleanup(s_client);
        s_client = NULL;
    }
}

static int post_once(const char *body, esp_err_t *err_out)
{
    if (!s_client) {
        esp_http_client_config_t cfg = {
            .url = s_url,
            .method = HTTP_METHOD_POST,
            .timeout_ms = 8000,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .keep_alive_enable = true,
        };
        s_client = esp_http_client_init(&cfg);
        if (!s_client) {
            *err_out = ESP_ERR_NO_MEM;
            return -1;
        }
        esp_http_client_set_header(s_client, "Content-Type", "application/json");
        esp_http_client_set_header(s_client, "X-API-Key", s_cfg.api_key);
    }
    esp_http_client_set_post_field(s_client, body, strlen(body));
    esp_err_t err = esp_http_client_perform(s_client);
    *err_out = err;
    if (err != ESP_OK) {
        drop_client();
        return -1;
    }
    return esp_http_client_get_status_code(s_client);
}

static int post(const char *body)
{
    int64_t started = esp_timer_get_time();
    bool reused = s_client != NULL;
    esp_err_t err;
    int status = post_once(body, &err);
    if (status < 0 && reused) {
        /* The kept connection had gone stale; one more try on a fresh one. */
        status = post_once(body, &err);
    }

    taskENTER_CRITICAL(&s_mux);
    s_status.last_http_status = status;
    if (status == 202) {
        s_status.sent_ok++;
    } else {
        s_status.sent_failed++;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (status == 202) {
        if (s_on_accepted) {
            s_on_accepted();
        }
        ESP_LOGI(TAG, "sent %s in %lld ms", body, (long long)(esp_timer_get_time() - started) / 1000);
    } else {
        /* 401 = wrong key, 404 = device id not in the hub's sensors.yaml,
         * 422 = a value outside the hub's plausible range. */
        ESP_LOGW(TAG, "push failed: %s (status %d)", status >= 0 ? "hub refused" : esp_err_to_name(err), status);
        drop_client();
    }
    return status;
}

static void read_climate(reading_t *now)
{
    float t, h;
    esp_err_t err = dht11_read(BOARD_DHT11_GPIO, &t, &h);
    if (err != ESP_OK) {
        /* One bad frame is common on a DHT11; the next read is 10 s away. */
        ESP_LOGD(TAG, "dht11 read failed: %s", esp_err_to_name(err));
        return;
    }
    now->temperature_c = t;
    now->humidity_pct = h;
    now->have_climate = true;
    taskENTER_CRITICAL(&s_mux);
    s_status.temperature_c = t;
    s_status.humidity_pct = h;
    s_status.have_climate = true;
    s_climate_at_us = esp_timer_get_time();
    taskEXIT_CRITICAL(&s_mux);
}

/* Why `now` should go to the hub, or NULL if it need not. */
static const char *reason_to_send(const reading_t *now, int64_t t)
{
    if (!s_sent_any) {
        return "first";
    }
    if (now->motion != s_sent.motion) {
        return "motion";
    }
    if (now->motion && t - s_sent_at_us / 1000000 >= MOTION_REPEAT_S) {
        return "motion continues";
    }
    if (now->have_climate && t - s_climate_sent_at_us / 1000000 >= CLIMATE_MIN_INTERVAL_S &&
        (!s_sent.have_climate || fabsf(now->temperature_c - s_sent.temperature_c) >= CLIMATE_STEP ||
         fabsf(now->humidity_pct - s_sent.humidity_pct) >= CLIMATE_STEP)) {
        return "climate";
    }
    if (t - s_sent_at_us / 1000000 >= (int64_t)s_cfg.heartbeat_s) {
        return "heartbeat";
    }
    return NULL;
}

static bool send_now(const reading_t *now)
{
    char body[96];
    if (now->have_climate) {
        snprintf(body, sizeof(body), "{\"motion\":%s,\"temperature\":%.1f,\"humidity\":%.1f}",
                 now->motion ? "true" : "false", now->temperature_c, now->humidity_pct);
    } else {
        snprintf(body, sizeof(body), "{\"motion\":%s}", now->motion ? "true" : "false");
    }
    if (post(body) != 202) {
        return false;
    }
    int64_t at = esp_timer_get_time();
    taskENTER_CRITICAL(&s_mux);
    s_sent = *now;
    s_sent_any = true;
    s_sent_at_us = at;
    if (now->have_climate) {
        s_climate_sent_at_us = at;
    }
    taskEXIT_CRITICAL(&s_mux);
    return true;
}

static void reporter_task(void *arg)
{
    /* Give Wi-Fi a moment, or the first reading after boot waits for a retry. */
    if (s_online) {
        net_wait(20000);
    }

    reading_t now = {.motion = pir_level()};
    read_climate(&now);
    int64_t next_climate_read = now_s() + CLIMATE_READ_EVERY_S;
    int64_t retry_at = 0;
    int retry_delay = RETRY_FIRST_S;
    /* A start the hub has not seen yet, even if motion has stopped since. */
    bool unsent_start = false;
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));

    for (;;) {
        esp_task_wdt_reset();
        bool motion;
        /* Wake at once on motion, otherwise once a second to check the clocks. */
        while (xQueueReceive(s_motion, &motion, pdMS_TO_TICKS(1000)) == pdTRUE) {
            now.motion = motion;
            unsent_start |= motion && !s_sent.motion;
            /* A new change goes out now, not when a failed push's backoff ends. */
            retry_at = 0;
            if (uxQueueMessagesWaiting(s_motion) == 0) {
                break;
            }
        }
        int64_t t = now_s();
        if (t >= next_climate_read) {
            read_climate(&now);
            next_climate_read = t + CLIMATE_READ_EVERY_S;
        }

        /* Report the start first; the stop then goes out on the next pass. */
        reading_t out = now;
        out.motion |= unsent_start;
        s_status.pending = s_online && reason_to_send(&out, t) != NULL;
        if (!s_status.pending || t < retry_at || !net_connected()) {
            continue;
        }
        /* An update check has the network; it goes out once that is done. */
        if (xSemaphoreTake(s_link, 0) != pdTRUE) {
            continue;
        }
        const char *why = reason_to_send(&out, t);
        ESP_LOGD(TAG, "sending: %s", why);
        bool sent = send_now(&out);
        xSemaphoreGive(s_link);
        if (sent) {
            unsent_start = false;
            retry_delay = RETRY_FIRST_S;
            retry_at = 0;
            s_status.pending = false;
        } else {
            retry_at = t + retry_delay;
            retry_delay = retry_delay * 2 > RETRY_MAX_S ? RETRY_MAX_S : retry_delay * 2;
        }
    }
}

void reporter_start(const settings_t *s, QueueHandle_t motion, bool online, void (*on_accepted)(void))
{
    s_cfg = *s;
    s_on_accepted = on_accepted;
    if (s_cfg.heartbeat_s < 60) {
        s_cfg.heartbeat_s = 60;
    }
    s_motion = motion;
    s_online = online;
    if (online && strncmp(s_cfg.hub_url, "https://", 8)) {
        ESP_LOGE(TAG, "hub %s is not https: nothing is sent, so the key stays private", s_cfg.hub_url);
        s_online = false;
    }
    snprintf(s_url, sizeof(s_url), "%s/v1/sensors/%s/readings", s_cfg.hub_url, s_cfg.device_id);
    s_link = xSemaphoreCreateMutex();
    xTaskCreate(reporter_task, "report", 6144, NULL, 5, NULL);
}

void reporter_status(reporter_status_t *out)
{
    int64_t t = esp_timer_get_time();
    taskENTER_CRITICAL(&s_mux);
    *out = s_status;
    out->climate_age_s = s_status.have_climate ? (t - s_climate_at_us) / 1000000 : -1;
    out->last_sent_age_s = s_sent_any ? (t - s_sent_at_us) / 1000000 : -1;
    taskEXIT_CRITICAL(&s_mux);
}

bool reporter_pause(int timeout_ms)
{
    if (!s_link || xSemaphoreTake(s_link, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return false;
    }
    drop_client();
    return true;
}

void reporter_resume(void)
{
    xSemaphoreGive(s_link);
}
