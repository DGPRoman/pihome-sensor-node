#include "pir.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/task.h"

static const char *TAG = "pir";

static int s_gpio;
static int s_led = -1;
static QueueHandle_t s_out;
static TaskHandle_t s_task;
static volatile bool s_level;

static void IRAM_ATTR on_edge(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    portYIELD_FROM_ISR(woken);
}

static void show(bool motion)
{
    if (s_led >= 0) {
        gpio_set_level(s_led, motion);
    }
}

static void pir_task(void *arg)
{
    bool reported = gpio_get_level(s_gpio);
    s_level = reported;
    show(reported);
    xQueueSend(s_out, &reported, portMAX_DELAY);
    ESP_LOGI(TAG, "start level %d", reported);

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* Let the line settle; a PIR output does not chatter, but a long
         * unshielded wire can pick up a spike. */
        vTaskDelay(pdMS_TO_TICKS(50));
        bool now = gpio_get_level(s_gpio);
        s_level = now;
        show(now);
        if (now != reported) {
            reported = now;
            ESP_LOGI(TAG, "motion %s", now ? "started" : "stopped");
            xQueueSend(s_out, &now, portMAX_DELAY);
        }
    }
}

void pir_start(int gpio, int led_gpio, QueueHandle_t out)
{
    s_gpio = gpio;
    s_led = led_gpio;
    s_out = out;
    if (led_gpio >= 0) {
        /* GPIO2 is a strapping pin, but only at reset: driving it afterwards is safe. */
        gpio_config_t led = {.pin_bit_mask = 1ULL << led_gpio, .mode = GPIO_MODE_OUTPUT};
        ESP_ERROR_CHECK(gpio_config(&led));
        gpio_set_level(led_gpio, 0);
    }
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        /* Keeps the input at "no motion" if the sensor is unplugged. */
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    xTaskCreate(pir_task, "pir", 2560, NULL, 6, &s_task);
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_ERR_INVALID_STATE) { /* already installed by another driver */
        ESP_ERROR_CHECK(err);
    }
    ESP_ERROR_CHECK(gpio_isr_handler_add(gpio, on_edge, NULL));
}

bool pir_level(void)
{
    return s_level;
}
