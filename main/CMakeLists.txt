idf_component_register(
    SRCS "main.c" "dht11.c" "pir.c" "settings.c" "net.c" "reporter.c" "policy.c" "console.c" "ota.c" "manifest.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_gpio esp_timer nvs_flash esp_wifi esp_netif esp_event
                  esp_http_client esp-tls mbedtls console
                  app_update esp_app_format esp_https_ota esp_partition json
)
include(${CMAKE_CURRENT_LIST_DIR}/env.cmake)
