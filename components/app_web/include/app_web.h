// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_WEB_PIN_BYTES 7

/* Called on the server task after settings were saved. */
typedef void (*app_web_saved_cb_t)(void *ctx);

/* Start the setup page on port 80 with a new random PIN, returned in pin.
 * Plain HTTP: use on a trusted network only. Not thread-safe against stop. */
esp_err_t app_web_start(app_web_saved_cb_t saved, void *ctx, char pin[APP_WEB_PIN_BYTES]);

/* Stop the server. Never call from the saved callback. */
void app_web_stop(void);

#ifdef __cplusplus
}
#endif
