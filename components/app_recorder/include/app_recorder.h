// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_RECORDER_READY,
    APP_RECORDER_RECORDING,
    APP_RECORDER_SENDING,
   APP_RECORDER_FAILED,
} app_recorder_state_t;

/* Called on the recorder task. title and body are UTF-8, valid only during the call. */
typedef void (*app_recorder_status_cb_t)(app_recorder_state_t state, const char *title,
                                         const char *body, void *ctx);

/* A transcribed note awaiting the user's decision. Same threading as status. */
typedef void (*app_recorder_draft_cb_t)(const char *title, const char *text, uint8_t priority,
                                        void *ctx);

/* AI button clicked or held. Called from the button timer; must return quickly. */
typedef void (*app_recorder_button_cb_t)(void *ctx);

typedef struct {
    app_recorder_status_cb_t status;
    app_recorder_draft_cb_t draft;
    app_recorder_button_cb_t click;
    app_recorder_button_cb_t hold;
    void *ctx;
} app_recorder_callbacks_t;

/* Start Wi-Fi, the AI button and the recorder task. Call once, after NVS init. */
esp_err_t app_recorder_start(const app_recorder_callbacks_t *callbacks);

/* Start recording, stop recording, or retry an unsent one. Never blocks. */
void app_recorder_toggle(void);

/* Throw away the running or unsent recording. Never blocks. */
void app_recorder_cancel(void);

/* Block until the station has an IP address. */
bool app_recorder_wait_network(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
