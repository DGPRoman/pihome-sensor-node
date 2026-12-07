#include "pir.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/task.h"

static const char *TAG = "pir";

static int s_gpio;
static QueueHandle_t s_out;
static TaskHandle_t s_task;
static volatile bool s_level;

static void IRAM_ATTR on_edge(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    portYIELD_FROM_ISR(woken);
}

static void pir_task(void *arg)
{
    bool reported = gpio_get_level(s_gpio);
    s_level = reported;
    xQueueSend(s_out, &reported, portMAX_DELAY);
    ESP_LOGI(TAG, "start level %d", reported);

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* Let the line settle; a PIR output does not chatter, but a long
         * unshielded wire can pick up a spike. */
        vTaskDelay(pdMS_TO_TICKS(50));
        bool now = gpio_get_level(s_gpio);
        s_level = now;
        if (now != reported) {
            reported = now;
            ESP_LOGI(TAG, "motion %s", now ? "started" : "stopped");
            xQueueSend(s_out, &now, portMAX_DELAY);
        }
    }
}

void pir_start(int gpio, QueueHandle_t out)
{
    s_gpio = gpio;
    s_out = out;
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        /* Keeps the input at "no motion" if the sensor is unplugged. */
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    xTaskCreate(pir_task, "pir", 2560, NULL, 6, &s_task);
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(gpio, on_edge, NULL));
}

bool pir_level(void)
{
    return s_level;
}
