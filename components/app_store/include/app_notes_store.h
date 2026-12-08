// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_NOTE_TITLE_BYTES 128
#define APP_NOTE_TEXT_BYTES  6000
#define APP_NOTE_MAX_COUNT   150
#define APP_NOTE_PRIORITY_HIGH   1
#define APP_NOTE_PRIORITY_NORMAL 2
#define APP_NOTE_PRIORITY_LOW    3

typedef struct {
    uint32_t id;     /* Assigned by add; never 0. */
    int64_t created; /* Unix time, or 0 when the clock was not set. */
    uint8_t priority;
    char title[APP_NOTE_TITLE_BYTES];
    uint8_t open_todos; /* Filled by list and read; not stored. */
    uint8_t archived;   /* 1 when moved out of the main lists. */
} app_note_info_t;

typedef struct {
    app_note_info_t info;
    char text[APP_NOTE_TEXT_BYTES];
} app_note_t;

/* Mount the notes partition. Call once before any other function here.
 * The other functions are safe from any task; notes survive restarts. */
esp_err_t app_notes_store_init(void);

/* Save a new note. note->info.id is ignored and written on success.
 * ESP_ERR_NO_MEM when APP_NOTE_MAX_COUNT notes exist. */
esp_err_t app_notes_store_add(app_note_t *note);

/* Fill out with up to capacity entries, newest first. */
esp_err_t app_notes_store_list(app_note_info_t *out, size_t capacity, size_t *count);

esp_err_t app_notes_store_read(uint32_t id, app_note_t *out);
esp_err_t app_notes_store_set_priority(uint32_t id, uint8_t priority);
esp_err_t app_notes_store_set_archived(uint32_t id, bool archived);

/* Rewrite the title, priority and text of the saved note note->info.id. */
esp_err_t app_notes_store_update(const app_note_t *note);
esp_err_t app_notes_store_delete(uint32_t id);

#ifdef __cplusplus
}
#endif
