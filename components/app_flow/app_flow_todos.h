// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "app_notes_store.h"

#define FLOW_TODO_MAX        200
#define FLOW_TODO_TEXT_BYTES 160

typedef struct {
    uint32_t note_id;
    uint16_t offset; /* byte offset of the state character in the note text */
    bool done;
    uint8_t priority;
    char text[FLOW_TODO_TEXT_BYTES];
    char note_title[64];
} flow_todo_t;

/* List either the open or the finished to-dos of notes, in the order of notes.
 * scratch holds one note while reading. Returns the number written to out. */
size_t flow_todos_collect(const app_note_info_t *notes, size_t note_count, bool done,
                          app_note_t *scratch, flow_todo_t *out, size_t capacity);

/* Flip one to-do and save its note. scratch holds the note while working. */
esp_err_t flow_todos_toggle(const flow_todo_t *todo, app_note_t *scratch);
