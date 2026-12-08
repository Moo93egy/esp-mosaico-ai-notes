// SPDX-License-Identifier: Apache-2.0
/* One task owns the app state. Other tasks only post events to it. */
#include "app_flow.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_flow_text.h"
#include "app_flow_todos.h"
#include "app_notes_store.h"
#include "app_notes_ui.h"
#include "app_recorder.h"
#include "app_store.h"
#include "app_todo.h"
#include "app_web.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"

#define TIME_ZONE          "CET-1CEST,M3.5.0,M10.5.0/3" /* Norway */
#define TIME_SERVER        "pool.ntp.org"
#define SETUP_TIMEOUT_MS   (10 * 60 * 1000)
#define SETUP_NETWORK_MS   20000
#define SAVED_LINGER_MS    1500 /* Let the browser receive the reply. */
#define HOME_REFRESH_MS    60000 /* Dates change once the clock is set. */
#define TASK_STACK_BYTES   6144
#define TASK_PRIORITY      4
#define QUEUE_LENGTH       16
#define MAX_LINES          320
#define MESSAGE_BYTES      800
#define TICK_SHOWN_MS      450

typedef enum {
    PAGE_HOME,
    PAGE_RECORDING,
    PAGE_SENDING,
    PAGE_FAILED,
    PAGE_REVIEW,
    PAGE_DETAIL,
    PAGE_SETUP,
    PAGE_NOTICE,
    PAGE_SETTINGS,
    PAGE_TYPING,
} page_t;

typedef enum {
    EVENT_UI,
    EVENT_CLICK,
    EVENT_HOLD,
    EVENT_RECORDER,
    EVENT_DRAFT,
    EVENT_SAVED,
} event_type_t;

typedef struct {
    event_type_t type;
    app_ui_event_t ui;
    uint32_t value;
} event_t;

/* Large state in PSRAM. lock guards what the UI binders and recorder share. */
typedef struct {
    app_note_info_t notes[APP_NOTE_MAX_COUNT];
    size_t note_count;
    app_note_t shown;      /* The draft under review or the opened note. */
    text_line_t lines[MAX_LINES];
    size_t line_count;
    app_note_t incoming;   /* Written by the recorder task. */
    flow_todo_t todos[FLOW_TODO_MAX];
    size_t todo_count;
    app_note_t scratch;    /* Flow task only. */
    app_recorder_state_t recorder_state;
    char recorder_title[APP_NOTE_TITLE_BYTES];
    char recorder_body[MESSAGE_BYTES];
} data_t;

static const char *TAG = "app_flow";

static struct {
    data_t *data;
    SemaphoreHandle_t lock;
    QueueHandle_t events;
    page_t page;
    bool delete_armed;
    bool by_priority;
    app_ui_tab_t tab;
    app_prefs_t prefs;
    bool speaking_todo; /* The recording becomes a to-do. */
    uint32_t open_todos; /* In notes that are not archived. */
} flow;

static void post(event_type_t type, app_ui_event_t ui, uint32_t value)
{
    const event_t event = { .type = type, .ui = ui, .value = value };
    if (xQueueSend(flow.events, &event, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event dropped");
    }
}

static void lock(void)
{
    xSemaphoreTake(flow.lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(flow.lock);
}

/* ---- callbacks from the UI, recorder and web tasks ---- */

static void on_ui(app_ui_event_t event, uint32_t value, void *unused)
{
    (void)unused;
    post(EVENT_UI, event, value);
}

static bool on_row(uint32_t index, app_ui_row_t *out, void *unused)
{
    (void)unused;
    lock();
    const bool found = index < flow.data->note_count;
    if (found) {
        const app_note_info_t *note = &flow.data->notes[index];
        out->priority = note->priority;
        snprintf(out->title, sizeof(out->title), "%s", note->title);
        flow_format_date(note->created, out->date, sizeof(out->date));
        if (note->open_todos) {
            const size_t used = strlen(out->date);
            snprintf(out->date + used, sizeof(out->date) - used, " \xC2\xB7 %u to do",
                     note->open_todos);
        }
    }
    unlock();
    return found;
}

static bool on_line(uint32_t index, char *out, size_t capacity, app_ui_line_t *kind,
                    void *unused)
{
    (void)unused;
    lock();
    const bool found = index < flow.data->line_count;
    if (found) {
        const text_line_t line = flow.data->lines[index];
        snprintf(out, capacity, "%.*s", (int)line.bytes, flow.data->shown.text + line.start);
        *kind = APP_UI_TEXT;
        if (line.todo != FLOW_NO_TODO && line.first) {
            *kind = flow.data->shown.text[line.todo] == APP_TODO_DONE ? APP_UI_TODO_DONE
                    : APP_UI_TODO_OPEN;
        }
    }
    unlock();
    return found;
}

static bool on_todo(uint32_t index, app_ui_todo_t *out, void *unused)
{
    (void)unused;
    lock();
    const bool found = index < flow.data->todo_count;
    if (found) {
        const flow_todo_t *todo = &flow.data->todos[index];
        out->done = todo->done;
        snprintf(out->text, sizeof(out->text), "%s", todo->text);
        snprintf(out->sub, sizeof(out->sub), "P%u \xC2\xB7 %s", todo->priority,
                 todo->note_title);
    }
    unlock();
    return found;
}

static void on_recorder_status(app_recorder_state_t state, const char *title, const char *body,
                               void *unused)
{
    (void)unused;
    lock();
    flow.data->recorder_state = state;
    snprintf(flow.data->recorder_title, sizeof(flow.data->recorder_title), "%s", title);
    snprintf(flow.data->recorder_body, sizeof(flow.data->recorder_body), "%s", body);
    unlock();
    post(EVENT_RECORDER, 0, 0);
}

static void on_draft(const char *title, const char *text, uint8_t priority, void *unused)
{
    (void)unused;
    lock();
    app_note_t *note = &flow.data->incoming;
    memset(&note->info, 0, sizeof(note->info));
    note->info.priority = priority;
    note->info.created = flow_now();
    snprintf(note->info.title, sizeof(note->info.title), "%s", title);
    snprintf(note->text, sizeof(note->text), "%s", text);
    unlock();
    post(EVENT_DRAFT, 0, 0);
}

static void on_click(void *unused)
{
    (void)unused;
    post(EVENT_CLICK, 0, 0);
}

static void on_hold(void *unused)
{
    (void)unused;
    post(EVENT_HOLD, 0, 0);
}

static void on_saved(void *unused)
{
    (void)unused;
    post(EVENT_SAVED, 0, 0);
}

/* ---- pages (flow task only) ---- */

static void open_setup(void);

/* Most urgent first; within a priority the newest first. */
static int by_priority(const void *a, const void *b)
{
    const app_note_info_t *left = a;
    const app_note_info_t *right = b;
    if (left->priority != right->priority) {
        return (int)left->priority - (int)right->priority;
    }
    if (left->created != right->created) {
        return left->created < right->created ? 1 : -1;
    }
    return left->id < right->id ? 1 : -1;
}

/* Rebuild the to-do list from the saved notes. */
static void load_todos(void)
{
    flow_todo_t *list = heap_caps_malloc(sizeof(flow.data->todos), MALLOC_CAP_SPIRAM);
    if (!list) {
        ESP_LOGW(TAG, "no memory for the to-do list");
        return;
    }
    const size_t count = flow_todos_collect(flow.data->notes, flow.data->note_count,
                                            flow.tab == APP_UI_TAB_DONE,
                                            &flow.data->scratch, list, FLOW_TODO_MAX);
    lock();
    memcpy(flow.data->todos, list, count * sizeof(*list));
    flow.data->todo_count = count;
    unlock();
    free(list);
}

/* Put the home screen up from what is already loaded. */
static void draw_home(void)
{
    app_ui_home_t home = {
        .notes = (uint32_t)flow.data->note_count,
        .todos = (uint32_t)flow.data->todo_count,
        .tab = flow.tab,
        .by_priority = flow.by_priority,
    };
    home.open_todos = flow.open_todos;
    flow.page = PAGE_HOME;
    app_notes_ui_show_home(&home);
}

static void show_home(void)
{
    app_note_info_t *list = heap_caps_malloc(sizeof(flow.data->notes), MALLOC_CAP_SPIRAM);
    size_t count = 0;
    if (list && app_notes_store_list(list, APP_NOTE_MAX_COUNT, &count) == ESP_OK) {
        if (flow.by_priority) {
            qsort(list, count, sizeof(*list), by_priority);
        }
        /* The Archived view lists archived notes, Done history from all notes,
         * and the other tabs the notes that are not archived. */
        const uint8_t want = flow.tab == APP_UI_TAB_ARCHIVE ? 1 : 0;
        size_t kept = 0;
        uint32_t open = 0;
        for (size_t i = 0; i < count; ++i) {
            if (!list[i].archived) {
                open += list[i].open_todos;
            }
            if (flow.tab == APP_UI_TAB_DONE || list[i].archived == want) {
                list[kept++] = list[i];
            }
        }
        lock();
        memcpy(flow.data->notes, list, kept * sizeof(*list));
        flow.data->note_count = kept;
        flow.open_todos = open;
        unlock();
    } else {
        ESP_LOGW(TAG, "notes could not be listed");
    }
    free(list);
    if (flow.tab == APP_UI_TAB_ARCHIVE) {
        lock();
        flow.data->todo_count = 0;
        unlock();
    } else {
        load_todos();
    }
    draw_home();
}

static void show_notice(const char *title, const char *body)
{
    flow.page = PAGE_NOTICE;
    app_notes_ui_show_message(title, body, NULL, "Back");
}

static void show_note(page_t page)
{
    char date[32];
    lock();
    flow.data->line_count = flow_wrap(flow.data->shown.text, flow.data->lines, MAX_LINES);
    unlock();
    flow_format_date(flow.data->shown.info.created, date, sizeof(date));
    flow.page = page;
    flow.delete_armed = false;
    app_notes_ui_show_note(flow.data->shown.info.title, date, (uint32_t)flow.data->line_count,
                           flow.data->shown.info.priority,
                           page == PAGE_REVIEW ? "Discard" : "Delete",
                           page == PAGE_REVIEW ? NULL :
                           flow.data->shown.info.archived ? "Restore" : "Archive",
                           page == PAGE_REVIEW ? "Save" : "Back");
}

static void open_note(uint32_t index)
{
    lock();
    const uint32_t id = index < flow.data->note_count ? flow.data->notes[index].id : 0;
    flow.data->line_count = 0; /* shown is about to change. */
    unlock();
    if (id && app_notes_store_read(id, &flow.data->shown) == ESP_OK) {
        show_note(PAGE_DETAIL);
    } else {
        show_home();
    }
}

static void save_draft(void)
{
    const esp_err_t err = app_notes_store_add(&flow.data->shown);
    if (err == ESP_OK) {
        flow.tab = APP_UI_TAB_NOTES; /* Show where the new note landed. */
        show_home();
        return;
    }
    ESP_LOGW(TAG, "save failed: %s", esp_err_to_name(err));
    /* Stay on the draft so nothing is lost. */
    app_notes_ui_set_note_left("Discard");
    app_notes_ui_show_note("Could not save", err == ESP_ERR_NO_MEM ? "Notes are full" :
                           "Storage error", (uint32_t)flow.data->line_count,
                           flow.data->shown.info.priority, "Discard", NULL, "Retry");
}

static void set_priority(uint8_t priority)
{
    flow.data->shown.info.priority = priority;
    if (flow.page == PAGE_DETAIL &&
            app_notes_store_set_priority(flow.data->shown.info.id, priority) != ESP_OK) {
        ESP_LOGW(TAG, "priority not saved");
    }
    app_notes_ui_set_priority(priority);
}

static void toggle_sort(void)
{
    flow.by_priority = !flow.by_priority;
    if (app_store_save_sort_by_priority(flow.by_priority) != ESP_OK) {
        ESP_LOGW(TAG, "sort order not saved");
    }
    const app_ui_home_t empty = { .tab = flow.tab };
    app_notes_ui_show_home(&empty); /* Back to the top of the list. */
    show_home();
}

/* Tick on the To do tab, untick on the Done tab; the row then moves across. */
static void tick_listed(uint32_t index)
{
    if (index >= flow.data->todo_count) {
        return;
    }
    flow_todo_t *todo = &flow.data->todos[index];
    if (flow_todos_toggle(todo, &flow.data->scratch) != ESP_OK) {
        ESP_LOGW(TAG, "tick not saved");
        show_home();
        return;
    }
    lock();
    todo->done = !todo->done;
    unlock();
    app_notes_ui_refresh_home();
    vTaskDelay(pdMS_TO_TICKS(TICK_SHOWN_MS));
    /* Taps made meanwhile point at rows that are about to move. */
    xQueueReset(flow.events);
    show_home();
}

static void apply_prefs(void)
{
    app_store_load_prefs(&flow.prefs);
    app_notes_ui_set_theme(flow.prefs.accent, flow.prefs.background, flow.prefs.user);
}

static void show_settings(void)
{
    flow.page = PAGE_SETTINGS;
    app_notes_ui_show_settings(flow.prefs.user, flow.prefs.accent, flow.prefs.background,
                               flow.prefs.rotation);
}

static void save_prefs(void)
{
    if (app_store_save_prefs(&flow.prefs) != ESP_OK) {
        ESP_LOGW(TAG, "settings not saved");
    }
}

static void settings_button(app_ui_event_t event, uint32_t value)
{
    if (event == APP_UI_ACCENT || event == APP_UI_BACKGROUND) {
        if (event == APP_UI_ACCENT) {
            flow.prefs.accent = (uint8_t)value;
        } else {
            flow.prefs.background = (uint8_t)value;
        }
        save_prefs();
        app_notes_ui_set_theme(flow.prefs.accent, flow.prefs.background, flow.prefs.user);
        show_settings();
    } else if (event == APP_UI_ROTATE) {
        flow.prefs.rotation = (uint16_t)((flow.prefs.rotation + 90) % 360);
        save_prefs();
        app_notes_ui_show_message("Rotating", "Restarting the app.", NULL, NULL);
        vTaskDelay(pdMS_TO_TICKS(SAVED_LINGER_MS));
        esp_restart(); /* The panel and touch take their rotation at start. */
    } else if (event == APP_UI_WEB) {
        open_setup();
    } else if (event == APP_UI_BACK) {
        show_home();
    }
}

/* Tick or untick the to-do on a screen line; plain lines do nothing. */
static void toggle_todo(uint32_t index)
{
    lock();
    const bool todo = index < flow.data->line_count &&
                      flow.data->lines[index].todo != FLOW_NO_TODO;
    if (todo) {
        char *state = &flow.data->shown.text[flow.data->lines[index].todo];
        *state = *state == APP_TODO_DONE ? APP_TODO_OPEN : APP_TODO_DONE;
    }
    unlock();
    if (!todo) {
        return;
    }
    /* A draft keeps its ticks until it is saved. */
    if (flow.page == PAGE_DETAIL && app_notes_store_update(&flow.data->shown) != ESP_OK) {
        ESP_LOGW(TAG, "tick not saved");
    }
    app_notes_ui_refresh_lines();
}

static void delete_shown(void)
{
    if (!flow.delete_armed) {
        flow.delete_armed = true;
        app_notes_ui_set_note_left("Sure?");
        return;
    }
    if (app_notes_store_delete(flow.data->shown.info.id) != ESP_OK) {
        ESP_LOGW(TAG, "delete failed");
    }
    show_home();
}

static void archive_shown(void)
{
    const bool archive = !flow.data->shown.info.archived;
    if (app_notes_store_set_archived(flow.data->shown.info.id, archive) != ESP_OK) {
        ESP_LOGW(TAG, "archive failed");
    }
    show_home();
}

static void open_setup(void)
{
    esp_netif_ip_info_t ip = {0};
    char pin[APP_WEB_PIN_BYTES];
    char text[256];
    flow.page = PAGE_NOTICE;
    app_notes_ui_show_message("Setup", "Waiting for Wi-Fi.", NULL, NULL);
    if (!app_recorder_wait_network(SETUP_NETWORK_MS) ||
            esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &ip) != ESP_OK) {
        show_notice("No Wi-Fi", "Set up Wi-Fi in Vibe Mode.");
        return;
    }
    if (app_web_start(on_saved, NULL, pin) != ESP_OK) {
        show_notice("Setup failed", "The setup page could not start.");
        return;
    }
    snprintf(text, sizeof(text), "On the same Wi-Fi, open\nhttp://" IPSTR "\nPIN: %s\n\nNot encrypted: the key is\nsent and stored in plain\ntext. Use a limited key.",
             IP2STR(&ip.ip), pin);
    flow.page = PAGE_SETUP;
    app_notes_ui_show_message("Setup", text, NULL, "Close");
}

static void close_setup(void)
{
    app_web_stop();
    apply_prefs(); /* The name may have changed. */
    show_home();
}

static void talk(void)
{
    flow.speaking_todo = false;
    flow.page = PAGE_RECORDING;
    app_notes_ui_show_message("Starting", "", "Cancel", "Stop");
    app_recorder_toggle();
}

static void recorder_changed(void)
{
    char title[APP_NOTE_TITLE_BYTES];
    char *body = malloc(MESSAGE_BYTES);
    if (!body) {
        return;
    }
    lock();
    const app_recorder_state_t state = flow.data->recorder_state;
    memcpy(title, flow.data->recorder_title, sizeof(title));
    memcpy(body, flow.data->recorder_body, MESSAGE_BYTES);
    unlock();
    switch (state) {
    case APP_RECORDER_RECORDING:
        if (flow.page == PAGE_RECORDING) {
            app_notes_ui_show_message(title, body, "Cancel", "Stop");
        }
        break;
    case APP_RECORDER_SENDING:
        flow.page = PAGE_SENDING;
        app_notes_ui_show_message(title, body, NULL, NULL);
        break;
    case APP_RECORDER_FAILED:
        flow.page = PAGE_FAILED;
        app_notes_ui_show_message(title, body, "Discard", "Retry");
        break;
    case APP_RECORDER_READY:
        if (strcmp(title, "Too short") == 0) {
            show_notice(title, "Nothing was recorded.");
        } else {
            show_home();
        }
        break;
    }
    free(body);
}

/* Save one or more to-do lines as their own note and show the To do tab. */
static void save_todo_note(const char *title, const char *lines, uint8_t priority)
{
    lock();
    flow.data->line_count = 0;
    app_note_t *note = &flow.data->shown;
    memset(&note->info, 0, sizeof(note->info));
    note->info.priority = priority;
    note->info.created = flow_now();
    snprintf(note->info.title, sizeof(note->info.title), "%s", title);
    snprintf(note->text, sizeof(note->text), "%s\n%.*s", APP_TODO_SECTION,
             (int)(sizeof(note->text) - 16), lines);
    unlock();
    const esp_err_t err = app_notes_store_add(&flow.data->shown);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "to-do not saved: %s", esp_err_to_name(err));
        show_notice("Not saved", err == ESP_ERR_NO_MEM ? "Notes are full." : "Storage error.");
        return;
    }
    flow.tab = APP_UI_TAB_TODO;
    show_home();
}

static void save_typed(void)
{
    char typed[128];
    char line[136];
    app_notes_ui_typed(typed, sizeof(typed));
    const char *start = typed;
    while (*start == ' ') {
        ++start;
    }
    if (!*start) {
        show_home();
        return;
    }
    snprintf(line, sizeof(line), "%c %s", APP_TODO_OPEN, start);
    save_todo_note(start, line, APP_NOTE_PRIORITY_NORMAL);
}

/* A spoken to-do: use the tasks the model heard, or else the words themselves. */
static void save_spoken(void)
{
    lock();
    app_note_t *heard = &flow.data->incoming;
    char *section = strstr(heard->text, "\n\n" APP_TODO_SECTION "\n");
    char *lines = malloc(APP_NOTE_TEXT_BYTES);
    char title[APP_NOTE_TITLE_BYTES];
    const uint8_t priority = heard->info.priority;
    snprintf(title, sizeof(title), "%s", heard->info.title);
    if (lines && section) {
        snprintf(lines, APP_NOTE_TEXT_BYTES, "%s", section + strlen("\n\n" APP_TODO_SECTION "\n"));
    } else if (lines) {
        snprintf(lines, APP_NOTE_TEXT_BYTES, "%c %.*s", APP_TODO_OPEN,
                 APP_NOTE_TEXT_BYTES - 16, heard->text);
        for (char *c = lines; *c; ++c) {
            if (*c == '\n') {
                *c = ' ';
            }
        }
    }
    const bool heard_something = heard->text[0] != '\0';
    unlock();
    if (!lines || !heard_something) {
        show_notice("Nothing heard", "No to-do was added.");
    } else {
        save_todo_note(title, lines, priority);
    }
    free(lines);
}

static void review_draft(void)
{
    if (flow.speaking_todo) {
        flow.speaking_todo = false;
        save_spoken();
        return;
    }
    lock();
    flow.data->line_count = 0;
    flow.data->shown = flow.data->incoming;
    unlock();
    show_note(PAGE_REVIEW);
}

static void on_button(app_ui_event_t event, uint32_t value)
{
    const bool left = event == APP_UI_LEFT;
    const bool right = event == APP_UI_RIGHT;
    switch (flow.page) {
    case PAGE_HOME:
        if (event == APP_UI_TALK) {
            talk();
        } else if (event == APP_UI_SETTINGS) {
            show_settings();
        } else if (event == APP_UI_TYPE) {
            if (app_notes_ui_show_typing() == ESP_GSP_OK) {
                flow.page = PAGE_TYPING;
            } else {
                show_notice("Keyboard failed", "The keyboard could not start.");
            }
        } else if (event == APP_UI_SPEAK) {
            talk();
            flow.speaking_todo = true;
        } else if (event == APP_UI_OPEN) {
            open_note(value);
        } else if (event == APP_UI_SORT) {
            toggle_sort();
        } else if (event == APP_UI_TAB) {
            flow.tab = (app_ui_tab_t)value;
            const app_ui_home_t empty = { .tab = flow.tab };
            app_notes_ui_show_home(&empty); /* Start the new list at the top. */
            show_home();
        } else if (event == APP_UI_TODO) {
            tick_listed(value);
        }
        break;
    case PAGE_RECORDING:
        if (left) {
            app_recorder_cancel();
        } else if (right) {
            app_recorder_toggle();
        }
        break;
    case PAGE_FAILED:
        if (left) {
            app_recorder_cancel();
        } else if (right) {
            flow.page = PAGE_SENDING;
            app_recorder_toggle();
        }
        break;
    case PAGE_REVIEW:
        if (event == APP_UI_LINE) {
            toggle_todo(value);
        } else if (event == APP_UI_PRIORITY) {
            set_priority((uint8_t)value);
        } else if (left) {
            show_home();
        } else if (right) {
            save_draft();
        }
        break;
    case PAGE_DETAIL:
        if (event == APP_UI_LINE) {
            toggle_todo(value);
        } else if (event == APP_UI_PRIORITY) {
            set_priority((uint8_t)value);
        } else if (event == APP_UI_ARCHIVE) {
            archive_shown();
        } else if (left) {
            delete_shown();
        } else if (right) {
            show_home();
        }
        break;
    case PAGE_SETUP:
        if (right) {
            close_setup();
        }
        break;
    case PAGE_NOTICE:
        if (right) {
            show_home();
        }
        break;
    case PAGE_SENDING:
        break;
    case PAGE_SETTINGS:
        settings_button(event, value);
        break;
    case PAGE_TYPING:
        if (left) {
            show_home();
        } else if (right) {
            save_typed();
        }
        break;
    }
}

static void handle(const event_t *event)
{
    switch (event->type) {
    case EVENT_UI:
        on_button(event->ui, event->value);
        break;
    case EVENT_CLICK:
        if (flow.page == PAGE_HOME || flow.page == PAGE_NOTICE) {
            talk();
        } else if (flow.page == PAGE_RECORDING || flow.page == PAGE_FAILED) {
            on_button(APP_UI_RIGHT, 0);
        }
        break;
    case EVENT_HOLD:
        if (flow.page == PAGE_SETUP) {
            close_setup();
        } else if (flow.page == PAGE_HOME || flow.page == PAGE_NOTICE) {
            open_setup();
        }
        break;
    case EVENT_RECORDER:
        recorder_changed();
        break;
    case EVENT_DRAFT:
        review_draft();
        break;
    case EVENT_SAVED:
        if (flow.page == PAGE_SETUP) {
            vTaskDelay(pdMS_TO_TICKS(SAVED_LINGER_MS));
            close_setup();
        }
        break;
    }
}

static void flow_task(void *unused)
{
    (void)unused;
    apply_prefs();
    show_home();
    app_settings_t settings;
    if (app_store_load_settings(&settings) != ESP_OK) {
        open_setup(); /* First run: go straight to setup. */
    }
    mbedtls_platform_zeroize(&settings, sizeof(settings));
    TickType_t setup_since = xTaskGetTickCount();
    while (true) {
        event_t event;
        if (xQueueReceive(flow.events, &event, pdMS_TO_TICKS(HOME_REFRESH_MS)) == pdTRUE) {
            const page_t before = flow.page;
            handle(&event);
            if (flow.page == PAGE_SETUP && before != PAGE_SETUP) {
                setup_since = xTaskGetTickCount();
            }
        } else if (flow.page == PAGE_HOME) {
            app_notes_ui_refresh_home(); /* Dates, without reordering. */
        }
        if (flow.page == PAGE_SETUP &&
                xTaskGetTickCount() - setup_since >= pdMS_TO_TICKS(SETUP_TIMEOUT_MS)) {
            close_setup();
        }
    }
}

esp_err_t app_flow_start(esp_gsp_handle_t ui)
{
    ESP_RETURN_ON_FALSE(ui && !flow.data, ESP_ERR_INVALID_STATE, TAG, "start once");
    flow.data = heap_caps_calloc(1, sizeof(*flow.data), MALLOC_CAP_SPIRAM);
    flow.lock = xSemaphoreCreateMutex();
    flow.events = xQueueCreate(QUEUE_LENGTH, sizeof(event_t));
    ESP_RETURN_ON_FALSE(flow.data && flow.lock && flow.events, ESP_ERR_NO_MEM, TAG, "memory");
    setenv("TZ", TIME_ZONE, 1);
    tzset();

    const app_ui_callbacks_t screens = {
        .event = on_ui, .row = on_row, .line = on_line, .todo = on_todo,
    };
    ESP_RETURN_ON_FALSE(app_notes_ui_start(ui, &screens) == ESP_GSP_OK, ESP_FAIL, TAG, "screens");
    flow.by_priority = app_store_load_sort_by_priority();
    const esp_err_t notes = app_notes_store_init();
    if (notes != ESP_OK) {
        ESP_LOGE(TAG, "notes storage unavailable: %s", esp_err_to_name(notes));
    }

    const app_recorder_callbacks_t recorder = {
        .status = on_recorder_status, .draft = on_draft, .click = on_click, .hold = on_hold,
    };
    const esp_err_t started = app_recorder_start(&recorder);
    if (started != ESP_OK) {
        app_notes_ui_show_message("Error", "The microphone or button could not start.",
                                  NULL, NULL);
        return started;
    }
    /* The recorder has brought up the network stack; time syncs once connected. */
    const esp_sntp_config_t clock = ESP_NETIF_SNTP_DEFAULT_CONFIG(TIME_SERVER);
    if (esp_netif_sntp_init(&clock) != ESP_OK) {
        ESP_LOGW(TAG, "network time unavailable");
    }
    ESP_RETURN_ON_FALSE(xTaskCreate(flow_task, "flow", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                    NULL) == pdPASS, ESP_ERR_NO_MEM, TAG, "task");
    return ESP_OK;
}
