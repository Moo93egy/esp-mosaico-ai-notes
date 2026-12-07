// SPDX-License-Identifier: Apache-2.0
#include "app_store.h"

#include <stdint.h>
#include <string.h>

#include "mbedtls/platform_util.h"
#include "nvs.h"

#define NAMESPACE "ainotes"

const char *app_store_default_model(app_provider_t provider)
{
    return provider == APP_PROVIDER_OPENROUTER ? "google/gemini-3.8-flash" : "gemini-3.8-flash";
}

static esp_err_t get_string(nvs_handle_t nvs, const char *key, char *out, size_t capacity)
{
    size_t length = capacity;
    return nvs_get_str(nvs, key, out, &length);
}

esp_err_t app_store_load_settings(app_settings_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    uint8_t provider = APP_PROVIDER_GOOGLE;
    err = nvs_get_u8(nvs, "provider", &provider);
    if (err == ESP_OK) {
        err = get_string(nvs, "api_key", out->api_key, sizeof(out->api_key));
    }
    if (err == ESP_OK) {
        err = get_string(nvs, "model", out->model, sizeof(out->model));
    }
    if (err == ESP_OK) {
        err = get_string(nvs, "language", out->language, sizeof(out->language));
    }
    nvs_close(nvs);
    if (err == ESP_OK && (!out->api_key[0] || provider > APP_PROVIDER_OPENROUTER)) {
        err = ESP_ERR_NVS_NOT_FOUND;
    }
    if (err != ESP_OK) {
        mbedtls_platform_zeroize(out, sizeof(*out));
        return err;
    }
    out->provider = (app_provider_t)provider;
    return ESP_OK;
}

esp_err_t app_store_save_settings(const app_settings_t *settings)
{
    if (!settings) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, "provider", (uint8_t)settings->provider);
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, "api_key", settings->api_key);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, "model", settings->model);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, "language", settings->language);
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

esp_err_t app_store_clear_settings(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    static const char *const keys[] = { "provider", "api_key", "model", "language" };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        const esp_err_t erased = nvs_erase_key(nvs, keys[i]);
        if (erased != ESP_OK && erased != ESP_ERR_NVS_NOT_FOUND) {
            err = erased;
        }
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

bool app_store_load_sort_by_priority(void)
{
    nvs_handle_t nvs;
    uint8_t value = 0;
    if (nvs_open(NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_u8(nvs, "sort", &value) != ESP_OK) {
            value = 0;
        }
        nvs_close(nvs);
    }
    return value == 1;
}

esp_err_t app_store_save_sort_by_priority(bool by_priority)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, "sort", by_priority ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

void app_store_load_prefs(app_prefs_t *out)
{
    memset(out, 0, sizeof(*out));
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return;
    }
    uint8_t accent = 0;
    uint8_t background = 0;
    uint16_t rotation = 0;
    if (nvs_get_u8(nvs, "accent", &accent) == ESP_OK) {
        out->accent = accent;
    }
    if (nvs_get_u8(nvs, "background", &background) == ESP_OK) {
        out->background = background;
    }
    if (nvs_get_u16(nvs, "rotation", &rotation) == ESP_OK && rotation < 360 &&
            rotation % 90 == 0) {
        out->rotation = rotation;
    }
    if (get_string(nvs, "user", out->user, sizeof(out->user)) != ESP_OK) {
        out->user[0] = '\0';
    }
    nvs_close(nvs);
}

esp_err_t app_store_save_prefs(const app_prefs_t *prefs)
{
    if (!prefs) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, "accent", prefs->accent);
    if (err == ESP_OK) {
        err = nvs_set_u8(nvs, "background", prefs->background);
    }
    if (err == ESP_OK) {
        err = nvs_set_u16(nvs, "rotation", prefs->rotation);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, "user", prefs->user);
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}
