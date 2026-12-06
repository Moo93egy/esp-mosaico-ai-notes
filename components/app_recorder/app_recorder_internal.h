// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "app_notes_store.h"
#include "app_store.h"
#include "esp_err.h"

#define NOTE_BODY_BYTES 768

typedef struct {
    char title[APP_NOTE_TITLE_BYTES];
    char body[NOTE_BODY_BYTES];      /* Reason, set on failure. */
    char text[APP_NOTE_TEXT_BYTES];  /* Note text, set on success. */
    uint8_t priority;
} note_result_t;

esp_err_t note_wifi_start(void);
bool note_wifi_wait(uint32_t timeout_ms);

/* Send one WAV file to the configured cloud API.
 * On failure out->title and out->body hold a readable reason. */
esp_err_t note_cloud_process(const app_settings_t *settings, const uint8_t *wav, size_t length,
                             note_result_t *out);
