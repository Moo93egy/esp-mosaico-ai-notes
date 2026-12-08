// SPDX-License-Identifier: Apache-2.0
/* One NVS blob per note in the app's own "notes" partition. */
#include "app_notes_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_todo.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

#define PARTITION      "notes"
#define NAMESPACE      "notes"
#define LAST_ID_KEY    "last_id"
#define KEY_BYTES      12
#define RECORD_MAGIC   0x3145544EU /* "NTE1" */

/* Followed by the title and text, both without terminators. */
typedef struct {
    uint32_t magic;
    uint32_t id;
    int64_t created;
    uint8_t priority;
    uint8_t archived; /* Older records stored 0 here. */
    uint16_t title_bytes;
    uint16_t text_bytes;
    uint16_t padding;
} record_t;

#define RECORD_MAX_BYTES (sizeof(record_t) + APP_NOTE_TITLE_BYTES + APP_NOTE_TEXT_BYTES)

static const char *TAG = "notes_store";
static SemaphoreHandle_t s_lock;
static uint8_t *s_record; /* PSRAM scratch, guarded by s_lock. */

static void key_for(uint32_t id, char key[KEY_BYTES])
{
    snprintf(key, KEY_BYTES, "n%08x", (unsigned)id);
}

esp_err_t app_notes_store_init(void)
{
    esp_err_t err = nvs_flash_init_partition(PARTITION);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        /* First run on this region: it may hold another app's old bytes. */
        ESP_LOGW(TAG, "formatting the notes partition (%s)", esp_err_to_name(err));
        ESP_RETURN_ON_ERROR(nvs_flash_erase_partition(PARTITION), TAG, "erase");
        err = nvs_flash_init_partition(PARTITION);
    }
    ESP_RETURN_ON_ERROR(err, TAG, "init");
    s_record = heap_caps_malloc(RECORD_MAX_BYTES, MALLOC_CAP_SPIRAM);
    s_lock = xSemaphoreCreateMutex();
    return s_record && s_lock ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t open_notes(nvs_open_mode_t mode, nvs_handle_t *out)
{
    return nvs_open_from_partition(PARTITION, NAMESPACE, mode, out);
}

/* Load a record into s_record. Caller holds s_lock. */
static esp_err_t load(nvs_handle_t nvs, const char *key, record_t *header)
{
    size_t length = RECORD_MAX_BYTES;
    ESP_RETURN_ON_ERROR(nvs_get_blob(nvs, key, s_record, &length), TAG, "read %s", key);
    if (length < sizeof(*header)) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(header, s_record, sizeof(*header));
    if (header->magic != RECORD_MAGIC || header->title_bytes >= APP_NOTE_TITLE_BYTES ||
            header->text_bytes >= APP_NOTE_TEXT_BYTES ||
            sizeof(*header) + header->title_bytes + header->text_bytes != length) {
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

static void unpack_info(const record_t *header, app_note_info_t *out)
{
    out->id = header->id;
    out->created = header->created;
    out->priority = header->priority;
    out->archived = header->archived ? 1 : 0;
    memcpy(out->title, s_record + sizeof(*header), header->title_bytes);
    out->title[header->title_bytes] = '\0';
    const size_t open = app_todo_count_open(
                            (const char *)s_record + sizeof(*header) + header->title_bytes,
                            header->text_bytes);
    out->open_todos = open > UINT8_MAX ? UINT8_MAX : (uint8_t)open;
}

static size_t bounded_length(const char *text, size_t capacity)
{
    size_t length = strnlen(text, capacity);
    if (length == capacity) {
        --length;
        while (length && ((unsigned char)text[length] & 0xC0) == 0x80) {
            --length; /* Do not split a UTF-8 character. */
        }
    }
    return length;
}

/* Build the record for note in s_record. Caller holds s_lock. Returns its size. */
static size_t pack(const app_note_t *note, uint32_t id)
{
    const record_t header = {
        .magic = RECORD_MAGIC,
        .id = id,
        .created = note->info.created,
        .priority = note->info.priority,
        .archived = note->info.archived ? 1 : 0,
        .title_bytes = (uint16_t)bounded_length(note->info.title, APP_NOTE_TITLE_BYTES),
        .text_bytes = (uint16_t)bounded_length(note->text, APP_NOTE_TEXT_BYTES),
    };
    memcpy(s_record, &header, sizeof(header));
    memcpy(s_record + sizeof(header), note->info.title, header.title_bytes);
    memcpy(s_record + sizeof(header) + header.title_bytes, note->text, header.text_bytes);
    return sizeof(header) + header.title_bytes + header.text_bytes;
}

esp_err_t app_notes_store_add(app_note_t *note)
{
    if (!note || !s_lock) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t nvs;
    esp_err_t err = open_notes(NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        size_t used = 0;
        uint32_t last = 0;
        err = nvs_get_used_entry_count(nvs, &used);
        if (err == ESP_OK) {
            err = nvs_get_u32(nvs, LAST_ID_KEY, &last);
            if (err == ESP_ERR_NVS_NOT_FOUND) {
                err = ESP_OK;
            }
        }
        size_t count = 0;
        nvs_iterator_t it = NULL;
        esp_err_t found = nvs_entry_find(PARTITION, NAMESPACE, NVS_TYPE_BLOB, &it);
        while (found == ESP_OK) {
            ++count;
            found = nvs_entry_next(&it);
        }
        nvs_release_iterator(it);
        if (err == ESP_OK && count >= APP_NOTE_MAX_COUNT) {
            err = ESP_ERR_NO_MEM;
        }
        if (err == ESP_OK) {
            const uint32_t id = last + 1;
            const size_t size = pack(note, id);
            char key[KEY_BYTES];
            key_for(id, key);
            /* The id advances first so a failed write never reuses a key. */
            err = nvs_set_u32(nvs, LAST_ID_KEY, id);
            if (err == ESP_OK) {
                err = nvs_set_blob(nvs, key, s_record, size);
            }
            if (err == ESP_OK) {
                err = nvs_commit(nvs);
            }
            if (err == ESP_OK) {
                note->info.id = id;
            }
        }
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t app_notes_store_update(const app_note_t *note)
{
    if (!note || !note->info.id || !s_lock) {
        return ESP_ERR_INVALID_ARG;
    }
    char key[KEY_BYTES];
    key_for(note->info.id, key);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t nvs;
    esp_err_t err = open_notes(NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        size_t existing = 0;
        err = nvs_get_blob(nvs, key, NULL, &existing); /* Never recreate a deleted note. */
        if (err == ESP_OK) {
            const size_t size = pack(note, note->info.id);
            err = nvs_set_blob(nvs, key, s_record, size);
        }
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
    return err;
}

static int newest_first(const void *a, const void *b)
{
    const app_note_info_t *left = a;
    const app_note_info_t *right = b;
    if (left->created != right->created) {
        return left->created < right->created ? 1 : -1;
    }
    return left->id < right->id ? 1 : -1;
}

esp_err_t app_notes_store_list(app_note_info_t *out, size_t capacity, size_t *count)
{
    if (!out || !count || !s_lock) {
        return ESP_ERR_INVALID_ARG;
    }
    *count = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t nvs;
    esp_err_t err = open_notes(NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        nvs_iterator_t it = NULL;
        esp_err_t found = nvs_entry_find(PARTITION, NAMESPACE, NVS_TYPE_BLOB, &it);
        while (found == ESP_OK && *count < capacity) {
            nvs_entry_info_t entry;
            nvs_entry_info(it, &entry);
            record_t header;
            if (load(nvs, entry.key, &header) == ESP_OK) {
                unpack_info(&header, &out[(*count)++]);
            }
            found = nvs_entry_next(&it);
        }
        nvs_release_iterator(it);
        nvs_close(nvs);
        qsort(out, *count, sizeof(*out), newest_first);
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK; /* Nothing saved yet. */
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t app_notes_store_read(uint32_t id, app_note_t *out)
{
    if (!out || !s_lock) {
        return ESP_ERR_INVALID_ARG;
    }
    char key[KEY_BYTES];
    key_for(id, key);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t nvs;
    esp_err_t err = open_notes(NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        record_t header;
        err = load(nvs, key, &header);
        if (err == ESP_OK) {
            unpack_info(&header, &out->info);
            memcpy(out->text, s_record + sizeof(header) + header.title_bytes, header.text_bytes);
            out->text[header.text_bytes] = '\0';
        }
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
    return err;
}

static esp_err_t change(uint32_t id, const uint8_t *priority, const uint8_t *archived)
{
    if (!s_lock) {
        return ESP_ERR_INVALID_STATE;
    }
    char key[KEY_BYTES];
    key_for(id, key);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t nvs;
    esp_err_t err = open_notes(NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        if (priority || archived) {
            record_t header;
            err = load(nvs, key, &header);
            if (err == ESP_OK) {
                if (priority) {
                    header.priority = *priority;
                }
                if (archived) {
                    header.archived = *archived;
                }
                memcpy(s_record, &header, sizeof(header));
                err = nvs_set_blob(nvs, key, s_record,
                                   sizeof(header) + header.title_bytes + header.text_bytes);
            }
        } else {
            err = nvs_erase_key(nvs, key);
        }
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t app_notes_store_set_priority(uint32_t id, uint8_t priority)
{
    if (priority < APP_NOTE_PRIORITY_HIGH || priority > APP_NOTE_PRIORITY_LOW) {
        return ESP_ERR_INVALID_ARG;
    }
    return change(id, &priority, NULL);
}

esp_err_t app_notes_store_set_archived(uint32_t id, bool archived)
{
    const uint8_t value = archived ? 1 : 0;
    return change(id, NULL, &value);
}

esp_err_t app_notes_store_delete(uint32_t id)
{
    return change(id, NULL, NULL);
}
