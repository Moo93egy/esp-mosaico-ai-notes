// SPDX-License-Identifier: Apache-2.0
#include "app_flow_todos.h"

#include <stdio.h>
#include <string.h>

#include "app_todo.h"

/* Copy at most capacity - 1 bytes without splitting a UTF-8 character. */
static void copy_text(char *out, size_t capacity, const char *text, size_t length)
{
    if (length >= capacity) {
        length = capacity - 1;
        while (length && ((unsigned char)text[length] & 0xC0) == 0x80) {
            --length;
        }
    }
    memcpy(out, text, length);
    out[length] = '\0';
}

static size_t collect_note(const app_note_t *note, bool done, flow_todo_t *out, size_t capacity)
{
    app_todo_scan_t scan = {0};
    size_t count = 0;
    const char *line = note->text;
    while (*line && count < capacity) {
        const size_t length = strcspn(line, "\n");
        if (app_todo_line(&scan, line, length) && (line[0] == APP_TODO_DONE) == done) {
            flow_todo_t *todo = &out[count++];
            todo->note_id = note->info.id;
            todo->offset = (uint16_t)(line - note->text);
            todo->done = done;
            todo->priority = note->info.priority;
            copy_text(todo->text, sizeof(todo->text), line + APP_TODO_PREFIX,
                      length - APP_TODO_PREFIX);
            copy_text(todo->note_title, sizeof(todo->note_title), note->info.title,
                      strlen(note->info.title));
        }
        line += length + (line[length] == '\n' ? 1 : 0);
    }
    return count;
}

size_t flow_todos_collect(const app_note_info_t *notes, size_t note_count, bool done,
                          app_note_t *scratch, flow_todo_t *out, size_t capacity)
{
    size_t count = 0;
    for (size_t i = 0; i < note_count && count < capacity; ++i) {
        if (app_notes_store_read(notes[i].id, scratch) == ESP_OK) {
            count += collect_note(scratch, done, out + count, capacity - count);
        }
    }
    return count;
}

esp_err_t flow_todos_toggle(const flow_todo_t *todo, app_note_t *scratch)
{
    const esp_err_t err = app_notes_store_read(todo->note_id, scratch);
    if (err != ESP_OK) {
        return err;
    }
    if (todo->offset >= strlen(scratch->text)) {
        return ESP_ERR_INVALID_STATE;
    }
    char *state = &scratch->text[todo->offset];
    if (*state != APP_TODO_OPEN && *state != APP_TODO_DONE) {
        return ESP_ERR_INVALID_STATE;
    }
    *state = todo->done ? APP_TODO_OPEN : APP_TODO_DONE;
    return app_notes_store_update(scratch);
}
