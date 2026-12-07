// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_STORE_KEY_BYTES      200
#define APP_STORE_MODEL_BYTES    96
#define APP_STORE_LANGUAGE_BYTES 32
#define APP_STORE_USER_BYTES     40

typedef enum {
    APP_PROVIDER_GOOGLE = 0,
    APP_PROVIDER_OPENROUTER = 1,
} app_provider_t;

typedef struct {
    app_provider_t provider;
    char api_key[APP_STORE_KEY_BYTES];
    char model[APP_STORE_MODEL_BYTES];       /* Empty means the provider default. */
    char language[APP_STORE_LANGUAGE_BYTES]; /* Empty means auto-detect. */
} app_settings_t;

/* Settings live in this app's namespace of the nvs partition.
 * The API key is stored unencrypted. All calls are safe from any task. */

/* ESP_ERR_NVS_NOT_FOUND when no key has been saved. out is cleared on failure.
 * The caller should wipe out after use. */
esp_err_t app_store_load_settings(app_settings_t *out);
esp_err_t app_store_save_settings(const app_settings_t *settings);

/* Erase the saved API key (and model and language). */
esp_err_t app_store_clear_settings(void);
const char *app_store_default_model(app_provider_t provider);

typedef struct {
    uint8_t accent;     /* colour index */
    uint8_t background; /* colour index */
    uint16_t rotation;  /* 0, 90, 180 or 270 degrees */
    char user[APP_STORE_USER_BYTES];
} app_prefs_t;

/* Look and name. Missing values load as zero or empty. */
void app_store_load_prefs(app_prefs_t *out);
esp_err_t app_store_save_prefs(const app_prefs_t *prefs);

/* Whether the note list is ordered by priority instead of date. */
bool app_store_load_sort_by_priority(void);
esp_err_t app_store_save_sort_by_priority(bool by_priority);

#ifdef __cplusplus
}
#endif
