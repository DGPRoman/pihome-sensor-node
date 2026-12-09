#include "board.h"
#include "console.h"
#include "esp_log.h"
#include "net.h"
#include "nvs_flash.h"
#include "ota.h"
#include "pir.h"
#include "reporter.h"
#include "settings.h"

static const char *TAG = "main";

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    settings_t s;
    ESP_ERROR_CHECK(settings_load(&s));
    bool online = settings_ready(&s);
    if (online) {
        net_start(&s);
    } else {
        ESP_LOGW(TAG, "not set up: readings are only logged. Type `help` for the setup commands.");
    }

    QueueHandle_t motion = xQueueCreate(8, sizeof(bool));
    pir_start(BOARD_PIR_GPIO, BOARD_LED_GPIO, motion);
    /* Before the reporter, whose first accepted report confirms a new image. */
    ota_start(&s, online);
    reporter_start(&s, motion, online);
    console_start();
}
