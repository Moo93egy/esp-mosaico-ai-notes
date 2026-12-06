// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "esp_err.h"
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Run the notes app on a started UI: storage, recorder, setup page and screens.
 * Call once after NVS init; everything lives until reboot. */
esp_err_t app_flow_start(esp_gsp_handle_t ui);

#ifdef __cplusplus
}
#endif
