#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_console.h"
#include "esp_system.h"
#include "net.h"
#include "pir.h"
#include "reporter.h"
#include "settings.h"

static int report(esp_err_t err)
{
    printf("%s\n", err == ESP_OK ? "saved, run `restart` to apply" : esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
}

static int cmd_wifi(int argc, char **argv)
{
    if (argc < 2 || argc > 3) {
        printf("usage: wifi <ssid> [password]   (quote values with spaces)\n");
        return 1;
    }
    esp_err_t err = settings_set_str("ssid", argv[1]);
    if (err == ESP_OK) {
        err = settings_set_str("password", argc == 3 ? argv[2] : "");
    }
    return report(err);
}

static int cmd_hub(int argc, char **argv)
{
    if (argc != 2 || (strncmp(argv[1], "http://", 7) && strncmp(argv[1], "https://", 8))) {
        printf("usage: hub <http(s)://host[:port]>\n");
        return 1;
    }
    size_t n = strlen(argv[1]);
    if (n && argv[1][n - 1] == '/') {
        argv[1][n - 1] = '\0';
    }
    return report(settings_set_str("hub_url", argv[1]));
}

static int cmd_key(int argc, char **argv)
{
    if (argc != 2) {
        printf("usage: key <sensor key>\n");
        return 1;
    }
    return report(settings_set_str("api_key", argv[1]));
}

static int cmd_device(int argc, char **argv)
{
    if (argc != 2) {
        printf("usage: device <id from the hub's sensors.yaml>\n");
        return 1;
    }
    return report(settings_set_str("device_id", argv[1]));
}

static int cmd_heartbeat(int argc, char **argv)
{
    int v = argc == 2 ? atoi(argv[1]) : 0;
    if (v < 60 || v > 3600) {
        printf("usage: heartbeat <60..3600 seconds>\n");
        return 1;
    }
    return report(settings_set_u32("heartbeat_s", (uint32_t)v));
}

static int cmd_status(int argc, char **argv)
{
    settings_t s;
    settings_load(&s);
    reporter_status_t r;
    reporter_status(&r);
    printf("wifi      %s (%s)\n", s.ssid[0] ? s.ssid : "-", net_connected() ? "connected" : "offline");
    printf("hub       %s\n", s.hub_url[0] ? s.hub_url : "-");
    printf("key       %s\n", s.api_key[0] ? "set" : "-");
    printf("device    %s\n", s.device_id);
    printf("heartbeat %lus\n", (unsigned long)s.heartbeat_s);
    printf("motion    %s\n", pir_level() ? "yes" : "no");
    if (r.have_climate) {
        printf("climate   %.1f C, %.0f %% (%llds ago)\n", r.temperature_c, r.humidity_pct, (long long)r.climate_age_s);
    } else {
        printf("climate   -\n");
    }
    printf("last push %d (%llds ago)%s, ok %lu, failed %lu\n", r.last_http_status, (long long)r.last_sent_age_s,
           r.pending ? ", waiting to send" : "", (unsigned long)r.sent_ok, (unsigned long)r.sent_failed);
    return 0;
}

static int cmd_forget(int argc, char **argv)
{
    esp_err_t err = settings_forget();
    printf("%s\n", err == ESP_OK ? "console settings cleared, run `restart` to use the built-in ones" : esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
}

static int cmd_restart(int argc, char **argv)
{
    esp_restart();
    return 0;
}

void console_start(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.prompt = "sensor>";
    esp_console_dev_uart_config_t uart_cfg = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_uart(&uart_cfg, &repl_cfg, &repl));

    const esp_console_cmd_t cmds[] = {
        {.command = "wifi", .help = "Set the Wi-Fi network: wifi <ssid> [password]", .func = cmd_wifi},
        {.command = "hub", .help = "Set the hub address: hub https://host", .func = cmd_hub},
        {.command = "key", .help = "Set the hub's sensor key", .func = cmd_key},
        {.command = "device", .help = "Set the device id (default sensor-node)", .func = cmd_device},
        {.command = "heartbeat", .help = "Longest silence in seconds; all is re-sent this often (default 300)", .func = cmd_heartbeat},
        {.command = "status", .help = "Show settings and the latest readings", .func = cmd_status},
        {.command = "forget", .help = "Clear console settings, back to the ones built from .env", .func = cmd_forget},
        {.command = "restart", .help = "Restart to apply saved settings", .func = cmd_restart},
    };
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
    }
    esp_console_register_help_command();
    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}
