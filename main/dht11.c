#include "dht11.h"

#include <stdint.h>
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rom/ets_sys.h"

/* Waits for the line to reach `level`; returns microseconds waited, or -1 on timeout. */
static int wait_for(int gpio, int level, int timeout_us)
{
    int64_t start = esp_timer_get_time();
    while (gpio_get_level(gpio) != level) {
        if (esp_timer_get_time() - start > timeout_us) {
            return -1;
        }
    }
    return (int)(esp_timer_get_time() - start);
}

esp_err_t dht11_read(int gpio, float *temperature_c, float *humidity_pct)
{
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    uint8_t d[5] = {0};
    esp_err_t err = ESP_OK;

    gpio_set_direction(gpio, GPIO_MODE_INPUT_OUTPUT_OD);
    gpio_set_pull_mode(gpio, GPIO_PULLUP_ONLY);

    /* Start signal: hold low for at least 18 ms. */
    gpio_set_level(gpio, 0);
    vTaskDelay(pdMS_TO_TICKS(20));

    /* The frame is ~4 ms of microsecond-level timing; an interrupt in the
     * middle of it corrupts a bit, so the whole read runs with them masked. */
    portENTER_CRITICAL(&mux);
    gpio_set_level(gpio, 1);
    ets_delay_us(30);
    if (wait_for(gpio, 0, 100) < 0 || wait_for(gpio, 1, 100) < 0 || wait_for(gpio, 0, 100) < 0) {
        err = ESP_ERR_TIMEOUT;
    }
    for (int i = 0; err == ESP_OK && i < 40; i++) {
        if (wait_for(gpio, 1, 80) < 0) {
            err = ESP_ERR_TIMEOUT;
            break;
        }
        int high_us = wait_for(gpio, 0, 100);
        if (high_us < 0) {
            err = ESP_ERR_TIMEOUT;
            break;
        }
        /* A 0 bit is ~26 us high, a 1 bit ~70 us. */
        d[i / 8] = (uint8_t)((d[i / 8] << 1) | (high_us > 40));
    }
    portEXIT_CRITICAL(&mux);

    gpio_set_level(gpio, 1);
    if (err != ESP_OK) {
        return err;
    }
    if ((uint8_t)(d[0] + d[1] + d[2] + d[3]) != d[4]) {
        return ESP_ERR_INVALID_CRC;
    }

    *humidity_pct = d[0] + d[1] / 10.0f;
    /* Bit 7 of the temperature decimal byte marks a negative value. */
    float t = d[2] + (d[3] & 0x7f) / 10.0f;
    *temperature_c = (d[3] & 0x80) ? -t : t;
    return ESP_OK;
}
