// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_recorder_internal.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "mbedtls/platform_util.h"

#define GOT_IP_BIT          BIT0

static const char *TAG = "note_net";
static EventGroupHandle_t s_events;

static void on_network(void *unused, esp_event_base_t base, int32_t id, void *data)
{
    (void)unused;
    (void)data;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_events, GOT_IP_BIT);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_events, GOT_IP_BIT);
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    }
}

esp_err_t note_wifi_start(void)
{
    s_events = xEventGroupCreate();
    ESP_RETURN_ON_FALSE(s_events, ESP_ERR_NO_MEM, TAG, "event group");

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    const esp_err_t loop = esp_event_loop_create_default();
    ESP_RETURN_ON_FALSE(loop == ESP_OK || loop == ESP_ERR_INVALID_STATE, loop, TAG, "loop");
    ESP_RETURN_ON_FALSE(esp_netif_create_default_wifi_sta(), ESP_FAIL, TAG, "station netif");
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "init");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_network,
                                                   NULL), TAG, "wifi events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_network,
                                                   NULL), TAG, "ip events");

    /* Credentials come from Vibe Mode and stay out of this app's source and flash. */
    app_config_wifi_t saved;
    ESP_RETURN_ON_ERROR(app_config_load_wifi(&saved), TAG, "no saved Wi-Fi");
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, saved.ssid, strnlen(saved.ssid, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, saved.password,
           strnlen(saved.password, sizeof(config.sta.password)));
    mbedtls_platform_zeroize(&saved, sizeof(saved));
    esp_err_t err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) {
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_config(WIFI_IF_STA, &config);
    }
    mbedtls_platform_zeroize(&config, sizeof(config));
    ESP_RETURN_ON_ERROR(err, TAG, "configure");
    return esp_wifi_start();
}

bool note_wifi_wait(uint32_t timeout_ms)
{
    return s_events && (xEventGroupWaitBits(s_events, GOT_IP_BIT, pdFALSE, pdTRUE,
                                            pdMS_TO_TICKS(timeout_ms)) & GOT_IP_BIT);
}

