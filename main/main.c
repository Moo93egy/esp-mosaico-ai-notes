// SPDX-License-Identifier: Apache-2.0
#include <string.h>

#include "app_display.h"
#include "app_flow.h"
#include "app_notes_ui.h"
#include "app_store.h"
#include "esp_check.h"
#include "esp_gsp_debug.h"
#include "esp_iris.h"
#include "esp_iris_service_profiles.h"
#include "esp_log.h"
#include "esp_system.h"
#include "iris_ota_support.h"
#include "iris_screen_mirror.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "ui_bundle.h"

static const char *TAG = "ai_notes";

#if CONFIG_NOTES_REMOTE_TOUCH
/* ESP-Iris pointer profile: lets a connected PC tap and swipe for testing.
 * Payload <BBhhHI>: phase (2 releases), id, x, y, reserved, sequence. */
static esp_err_t pointer_rpc(const esp_iris_rpc_request_t *request, uint8_t *response,
                             size_t response_capacity, size_t *response_size, void *user_ctx)
{
    if (request->payload_size != ESP_IRIS_POINTER_MESSAGE_SIZE || request->payload[0] > 2 ||
            response_capacity < ESP_IRIS_POINTER_MESSAGE_SIZE) {
        return ESP_ERR_INVALID_SIZE;
    }
    const int16_t x = (int16_t)(request->payload[2] | (request->payload[3] << 8));
    const int16_t y = (int16_t)(request->payload[4] | (request->payload[5] << 8));
    if (esp_gsp_inject_touch(user_ctx, x, y, request->payload[0] != 2) != ESP_GSP_OK) {
        return ESP_FAIL;
    }
    memcpy(response, request->payload, ESP_IRIS_POINTER_MESSAGE_SIZE);
    *response_size = ESP_IRIS_POINTER_MESSAGE_SIZE;
    return ESP_OK;
}
#endif

void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    /* Recovery must remain reachable even when the UI bundle cannot be loaded. */
    iris_ota_support_start();

    esp_gsp_config_t config;
    const esp_err_t err = ui_bundle_open(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GSP UI unavailable (0x%x); Recovery RPC remains active", err);
        return;
    }
    app_notes_ui_configure(&config);
    app_prefs_t prefs;
    app_store_load_prefs(&prefs);
    esp_gsp_esp_lcd_config_t display;
    const esp_err_t display_err = app_display_init(&display, prefs.rotation);
    if (display_err != ESP_OK && prefs.rotation) {
        ESP_LOGE(TAG, "Rotation %u failed; returning to 0", prefs.rotation);
        prefs.rotation = 0;
        if (app_store_save_prefs(&prefs) == ESP_OK) {
            esp_restart();
        }
    }
    if (display_err != ESP_OK) {
        ESP_LOGE(TAG, "Display unavailable (0x%x); Recovery RPC remains active", display_err);
        return;
    }
    esp_gsp_handle_t ui = NULL;
    ESP_ERROR_CHECK(iris_screen_mirror_init());
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start(&config, &display, &ui));
    ESP_ERROR_CHECK(iris_screen_mirror_attach(ui));
#if CONFIG_NOTES_REMOTE_TOUCH
    if (esp_iris_rpc_register(ESP_IRIS_POINTER_SERVICE_ID, ESP_IRIS_POINTER_METHOD_ID,
                              pointer_rpc, ui) != ESP_OK) {
        ESP_LOGW(TAG, "remote taps unavailable");
    }
#endif
    const esp_err_t flow = app_flow_start(ui);
    if (flow != ESP_OK) {
        ESP_LOGE(TAG, "App unavailable: %s", esp_err_to_name(flow));
    }
}
