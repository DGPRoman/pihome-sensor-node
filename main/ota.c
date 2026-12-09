#include "ota.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "net.h"
#include "reporter.h"

static const char *TAG = "ota";

#define OTA_FIRST_CHECK_S (3 * 60)    /* after boot, or after a new image is confirmed */
#define OTA_FIRST_JITTER_S (2 * 60)
#define OTA_INTERVAL_S (6 * 3600)
#define OTA_JITTER_S (30 * 60)
#define OTA_RETRY_S (15 * 60)         /* after a check that did not get an answer */
#define ROLLBACK_AFTER_S (5 * 60)
#define PAUSE_WAIT_MS 20000           /* for a push in flight, which may retry once */
#define MANIFEST_MAX 512

typedef struct {
    char version[32]; /* the size of esp_app_desc_t.version */
    char project[32];
    uint8_t sha256[32];
    int size;
} manifest_t;

static settings_t s_cfg;
static bool s_online;
static char s_manifest_url[sizeof(((settings_t *)0)->hub_url) + 32];
static char s_image_url[sizeof(((settings_t *)0)->hub_url) + 32];
static TaskHandle_t s_task;

/* Probation: set at boot for a new image, cleared by ota_confirm(). The mutex
 * keeps a late confirmation and the rollback from both acting. */
static volatile bool s_on_probation;
static SemaphoreHandle_t s_probation_lock;
static SemaphoreHandle_t s_confirmed;
static int64_t s_rollback_at_s;

/* What `version` and `status` show. */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_result[80] = "no check yet";
static int64_t s_checked_at_s = -1;
static int64_t s_next_at_s = -1;

static int64_t now_s(void)
{
    return esp_timer_get_time() / 1000000;
}

static void set_result(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void set_result(const char *fmt, ...)
{
    char buf[sizeof(s_result)];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    ESP_LOGI(TAG, "%s", buf);
    taskENTER_CRITICAL(&s_mux);
    memcpy(s_result, buf, sizeof(s_result));
    s_checked_at_s = now_s();
    taskEXIT_CRITICAL(&s_mux);
}

static void log_heap(const char *when)
{
    ESP_LOGI(TAG, "heap %s: free %lu, largest block %u, lowest since boot %lu", when,
             (unsigned long)esp_get_free_heap_size(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned long)esp_get_minimum_free_heap_size());
}

static esp_err_t add_key(esp_http_client_handle_t client)
{
    return esp_http_client_set_header(client, "X-API-Key", s_cfg.api_key);
}

/* ---- probation and rollback ---------------------------------------------- */

void ota_confirm(void)
{
    if (!s_on_probation) {
        return;
    }
    xSemaphoreTake(s_probation_lock, portMAX_DELAY);
    if (s_on_probation) {
        esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
        if (err == ESP_OK) {
            s_on_probation = false;
            ESP_LOGI(TAG, "the hub accepted a report: firmware %s confirmed", esp_app_get_description()->version);
            xSemaphoreGive(s_confirmed);
        } else {
            ESP_LOGE(TAG, "could not confirm this firmware: %s", esp_err_to_name(err));
        }
    }
    xSemaphoreGive(s_probation_lock);
}

/* Returns once the image is confirmed; reboots into the previous one if it is not
 * confirmed in time. */
static void serve_probation(void)
{
    ESP_LOGW(TAG, "firmware %s is new: it goes back to the previous one unless the hub accepts a report within %d s",
             esp_app_get_description()->version, ROLLBACK_AFTER_S);
    int64_t wait = s_rollback_at_s - now_s();
    if (wait > 0 && xSemaphoreTake(s_confirmed, (TickType_t)(wait * configTICK_RATE_HZ)) == pdTRUE) {
        return;
    }
    xSemaphoreTake(s_probation_lock, portMAX_DELAY);
    if (s_on_probation) {
        ESP_LOGE(TAG, "no report accepted in %d s: rolling back", ROLLBACK_AFTER_S);
        esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
        /* Only returns when there is nothing to go back to. */
        ESP_LOGE(TAG, "rollback failed (%s); keeping this firmware", esp_err_to_name(err));
        if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
            s_on_probation = false;
        }
    }
    xSemaphoreGive(s_probation_lock);
}

static void probation_task(void *arg)
{
    serve_probation();
    vTaskDelete(NULL);
}

/* ---- the check ----------------------------------------------------------- */

static bool parse_hex(const char *hex, uint8_t *out, size_t n)
{
    if (strlen(hex) != n * 2) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char b[3] = {hex[2 * i], hex[2 * i + 1], 0};
        char *end;
        out[i] = (uint8_t)strtoul(b, &end, 16);
        if (*end || !b[0] || b[0] == '+' || b[0] == '-' || b[0] == ' ') {
            return false;
        }
    }
    return true;
}

static bool parse_manifest(const char *body, manifest_t *m)
{
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        return false;
    }
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    const cJSON *project = cJSON_GetObjectItemCaseSensitive(root, "project");
    const cJSON *sha = cJSON_GetObjectItemCaseSensitive(root, "sha256");
    const cJSON *size = cJSON_GetObjectItemCaseSensitive(root, "size");
    bool ok = cJSON_IsString(version) && cJSON_IsString(project) && cJSON_IsString(sha) && cJSON_IsNumber(size) &&
              version->valuestring[0] && strlen(version->valuestring) < sizeof(m->version) &&
              strlen(project->valuestring) < sizeof(m->project) && parse_hex(sha->valuestring, m->sha256, 32) &&
              size->valuedouble >= 1 && size->valuedouble <= 16 * 1024 * 1024;
    if (ok) {
        strlcpy(m->version, version->valuestring, sizeof(m->version));
        strlcpy(m->project, project->valuestring, sizeof(m->project));
        m->size = (int)size->valuedouble;
    }
    cJSON_Delete(root);
    return ok;
}

/* The HTTP status, or -1 when the hub could not be reached. */
static int fetch_manifest(manifest_t *m, bool *parsed)
{
    *parsed = false;
    esp_http_client_config_t cfg = {
        .url = s_manifest_url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return -1;
    }
    add_key(client);
    int status = -1;
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
        status = esp_http_client_get_status_code(client);
        if (status == 200) {
            char *body = calloc(1, MANIFEST_MAX);
            if (body) {
                int n = esp_http_client_read_response(client, body, MANIFEST_MAX - 1);
                *parsed = n > 0 && parse_manifest(body, m);
                free(body);
            }
        }
    } else {
        ESP_LOGW(TAG, "manifest: %s", esp_err_to_name(err == ESP_OK ? ESP_FAIL : err));
    }
    esp_http_client_cleanup(client);
    return status;
}

/* SHA-256 of the first `len` bytes of `part`, which is what `sha256sum` gives
 * for the image file. esp_partition_get_sha256() would not do: for an app it
 * returns the hash the image carries, which leaves out its own last 32 bytes. */
static esp_err_t hash_partition(const esp_partition_t *part, int len, uint8_t out[32])
{
    const size_t chunk = 4096;
    uint8_t *buf = malloc(chunk);
    if (!buf) {
        return ESP_ERR_NO_MEM;
    }
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    esp_err_t err = ESP_OK;
    for (int off = 0; off < len && err == ESP_OK; off += chunk) {
        size_t n = len - off < (int)chunk ? (size_t)(len - off) : chunk;
        err = esp_partition_read(part, off, buf, n);
        if (err == ESP_OK) {
            mbedtls_sha256_update(&ctx, buf, n);
        }
    }
    mbedtls_sha256_finish(&ctx, out);
    mbedtls_sha256_free(&ctx);
    free(buf);
    return err;
}

/* Downloads and installs `m`, and restarts into it. Returns only on a failure:
 * true when trying again soon may help (the download broke off), false when the
 * same image would fail the same way. */
static bool install(const manifest_t *m)
{
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (!target) {
        set_result("%s offered, but there is no slot to write it to", m->version);
        return false;
    }
    if ((uint32_t)m->size > target->size) {
        set_result("%s offered, but its %d bytes do not fit the %lu-byte slot", m->version, m->size,
                   (unsigned long)target->size);
        return false;
    }

    esp_http_client_config_t http = {
        .url = s_image_url,
        .timeout_ms = 15000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
        .buffer_size = 2048,
    };
    esp_https_ota_config_t cfg = {
        .http_config = &http,
        .http_client_init_cb = add_key,
    };
    ESP_LOGI(TAG, "downloading %s into %s", m->version, target->label);
    int64_t started = esp_timer_get_time();
    esp_https_ota_handle_t ota = NULL;
    esp_err_t err = esp_https_ota_begin(&cfg, &ota);
    if (err != ESP_OK) {
        set_result("download of %s failed to start: %s", m->version, esp_err_to_name(err));
        return true;
    }

    /* The image says what it is in its first bytes; stop early if that does
     * not match what the manifest promised. */
    esp_app_desc_t desc;
    err = esp_https_ota_get_img_desc(ota, &desc);
    if (err != ESP_OK || strcmp(desc.project_name, m->project) || strcmp(desc.version, m->version)) {
        set_result("offered %s, but the image is %s %s", m->version, err == ESP_OK ? desc.project_name : "unreadable",
                   err == ESP_OK ? desc.version : "");
        esp_https_ota_abort(ota);
        return err != ESP_OK;
    }

    int logged_pct = 0;
    while ((err = esp_https_ota_perform(ota)) == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
        int pct = esp_https_ota_get_image_len_read(ota) * 100 / m->size;
        if (pct >= logged_pct + 25) {
            logged_pct = pct - pct % 25;
            ESP_LOGI(TAG, "%d%%", logged_pct);
        }
    }
    int len = esp_https_ota_get_image_len_read(ota);
    if (err != ESP_OK || !esp_https_ota_is_complete_data_received(ota)) {
        set_result("download of %s failed after %d bytes: %s", m->version, len, esp_err_to_name(err));
        esp_https_ota_abort(ota);
        return true;
    }
    log_heap("after the download");
    if (len != m->size) {
        set_result("%s: got %d bytes, the manifest says %d; not installed", m->version, len, m->size);
        esp_https_ota_abort(ota);
        return false;
    }

    /* What is in flash now, not what was meant to be sent: this also catches a
     * bad write. The boot partition has not been touched yet. */
    uint8_t got[32];
    err = hash_partition(target, len, got);
    if (err != ESP_OK || memcmp(got, m->sha256, sizeof(got))) {
        set_result("%s: SHA-256 %s; not installed", m->version, err == ESP_OK ? "does not match the manifest" : esp_err_to_name(err));
        esp_https_ota_abort(ota);
        return false;
    }

    /* Verifies the image and makes it the one to boot. */
    err = esp_https_ota_finish(ota);
    if (err != ESP_OK) {
        set_result("%s: %s; not installed", m->version, esp_err_to_name(err));
        return false;
    }
    set_result("installed %s in %lld s, restarting", m->version, (long long)(esp_timer_get_time() - started) / 1000000);
    vTaskDelay(pdMS_TO_TICKS(500)); /* let the log out */
    esp_restart();
    return false;
}

/* True when the check got an answer, so the next one can wait the full interval. */
static bool check(void)
{
    if (strncmp(s_cfg.hub_url, "https://", 8)) {
        set_result("updates are only fetched from an https hub");
        return true;
    }
    if (!net_connected()) {
        set_result("offline, will try again");
        return false;
    }
    if (!reporter_pause(PAUSE_WAIT_MS)) {
        set_result("a push is taking long, will try again");
        return false;
    }
    log_heap("before the check");

    manifest_t m = {0};
    bool parsed;
    int status = fetch_manifest(&m, &parsed);
    bool answered = true;
    const esp_app_desc_t *self = esp_app_get_description();
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
    esp_app_desc_t bad_desc;

    if (status == 404) {
        set_result("the hub offers no firmware");
    } else if (status != 200) {
        set_result(status < 0 ? "the hub did not answer" : "the hub answered %d", status);
        answered = false;
    } else if (!parsed) {
        set_result("the hub's manifest is not understood");
    } else if (strcmp(m.project, self->project_name)) {
        set_result("the hub offers firmware for %s, not this project", m.project);
    } else if (!strcmp(m.version, self->version)) {
        set_result("up to date (%s)", self->version);
    } else if (bad && esp_ota_get_partition_description(bad, &bad_desc) == ESP_OK && !strcmp(bad_desc.version, m.version)) {
        /* Trying it again would end the same way, every few hours. */
        set_result("%s offered, but it rolled back here before; waiting for another version", m.version);
    } else {
        ESP_LOGI(TAG, "%s offered, running %s", m.version, self->version);
        answered = !install(&m);
    }
    reporter_resume();
    return answered;
}

static int64_t jitter(int max_s)
{
    return esp_random() % (uint32_t)(max_s + 1);
}

static void ota_task(void *arg)
{
    if (s_on_probation) {
        serve_probation();
    }
    int64_t next = now_s() + OTA_FIRST_CHECK_S + jitter(OTA_FIRST_JITTER_S);
    for (;;) {
        taskENTER_CRITICAL(&s_mux);
        s_next_at_s = next;
        taskEXIT_CRITICAL(&s_mux);
        int64_t wait = next - now_s();
        bool asked = ulTaskNotifyTake(pdTRUE, wait > 0 ? (TickType_t)(wait * configTICK_RATE_HZ) : 0) > 0;
        if (!asked && now_s() < next) {
            continue;
        }
        bool answered = check();
        next = now_s() + (answered ? OTA_INTERVAL_S + jitter(OTA_JITTER_S) : OTA_RETRY_S + jitter(OTA_FIRST_JITTER_S));
    }
}

/* ---- public -------------------------------------------------------------- */

void ota_start(const settings_t *s, bool online)
{
    s_cfg = *s;
    s_online = online;
    snprintf(s_manifest_url, sizeof(s_manifest_url), "%s/v1/sensors/firmware", s_cfg.hub_url);
    snprintf(s_image_url, sizeof(s_image_url), "%s/v1/sensors/firmware.bin", s_cfg.hub_url);
    s_probation_lock = xSemaphoreCreateMutex();
    s_confirmed = xSemaphoreCreateBinary();

    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    s_on_probation = esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
    s_rollback_at_s = now_s() + ROLLBACK_AFTER_S;
    ESP_LOGI(TAG, "running %s %s from %s%s", esp_app_get_description()->project_name,
             esp_app_get_description()->version, running->label, s_on_probation ? ", on probation" : "");

    if (!online) {
        /* Without a hub there is nothing to check, and nothing to confirm a new
         * image with: it rolls back as it would after losing the hub. */
        if (s_on_probation) {
            xTaskCreate(probation_task, "probation", 4096, NULL, 1, NULL);
        }
        strlcpy(s_result, "not set up: no update checks", sizeof(s_result));
        return;
    }
    /* Low priority: an update can wait for anything else the device does. The
     * stack holds a TLS handshake. */
    xTaskCreate(ota_task, "ota", 8192, NULL, 1, &s_task);
}

esp_err_t ota_check_now(void)
{
    if (!s_task || s_on_probation) {
        return ESP_ERR_INVALID_STATE;
    }
    xTaskNotifyGive(s_task);
    return ESP_OK;
}

void ota_status(ota_status_t *out)
{
    memset(out, 0, sizeof(*out));
    out->partition = esp_ota_get_running_partition()->label;
    out->on_probation = s_on_probation;
    int64_t t = now_s();
    out->rollback_in_s = s_on_probation ? s_rollback_at_s - t : -1;
    taskENTER_CRITICAL(&s_mux);
    memcpy(out->last_result, s_result, sizeof(out->last_result));
    out->last_check_age_s = s_checked_at_s >= 0 ? t - s_checked_at_s : -1;
    out->next_check_in_s = s_task && !s_on_probation && s_next_at_s >= 0 ? s_next_at_s - t : -1;
    taskEXIT_CRITICAL(&s_mux);
}
