// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_UI_COLOR_COUNT 5 /* accent and background choices each */

typedef enum {
    APP_UI_TALK,
    APP_UI_SETTINGS,
    APP_UI_OPEN,       /* value: row index in the note list */
    APP_UI_LEFT,       /* left button of the message or note screen */
    APP_UI_RIGHT,      /* right or single button */
    APP_UI_PRIORITY,   /* value: 1..3 */
    APP_UI_SORT,
    APP_UI_LINE,       /* value: line index on the note screen */
    APP_UI_TAB,        /* value: app_ui_tab_t */
    APP_UI_TODO,       /* value: row index in the to-do or done list */
    APP_UI_ACCENT,     /* value: colour index */
    APP_UI_BACKGROUND, /* value: colour index */
    APP_UI_ROTATE,
    APP_UI_WEB,        /* settings: open the web setup page */
    APP_UI_BACK,       /* settings: return home */
    APP_UI_TYPE,       /* to-do tab: add by keyboard */
    APP_UI_SPEAK,      /* to-do tab: add by voice */
    APP_UI_ARCHIVE,    /* note screen: archive or restore */
} app_ui_event_t;

typedef enum {
    APP_UI_TAB_NOTES,
    APP_UI_TAB_TODO,
    APP_UI_TAB_DONE,
    APP_UI_TAB_ARCHIVE,
} app_ui_tab_t;

typedef struct {
    uint8_t priority;
    char title[128];
    char date[48];
} app_ui_row_t;

typedef enum {
    APP_UI_TEXT,      /* plain line */
    APP_UI_TODO_OPEN, /* line with an empty tick box */
    APP_UI_TODO_DONE, /* line with a ticked box */
} app_ui_line_t;

typedef struct {
    bool done;
    char text[160];
    char sub[96];
} app_ui_todo_t;

typedef struct {
    app_ui_tab_t tab;
    uint32_t notes;      /* rows in the note list */
    uint32_t todos;      /* rows in the to-do or done list */
    uint32_t open_todos; /* shown on the tab */
    bool by_priority;
} app_ui_home_t;

/* All callbacks run on the UI render task and must return quickly. */
typedef struct {
    void (*event)(app_ui_event_t event, uint32_t value, void *ctx);
    bool (*row)(uint32_t index, app_ui_row_t *out, void *ctx);
    bool (*line)(uint32_t index, char *out, size_t capacity, app_ui_line_t *kind,
                 void *ctx);
    bool (*todo)(uint32_t index, app_ui_todo_t *out, void *ctx);
    void *ctx;
} app_ui_callbacks_t;

/* Add the generated component directory. Call before starting the UI. */
void app_notes_ui_configure(esp_gsp_config_t *config);

/* Attach to a running UI. Call once; ui and callbacks' ctx live until reboot. */
esp_gsp_err_t app_notes_ui_start(esp_gsp_handle_t ui, const app_ui_callbacks_t *callbacks);

/* The functions below copy their text and are meant to be called from one task. */

/* Colours and the name above the tabs. Takes effect on the next screen shown. */
void app_notes_ui_set_theme(uint8_t accent, uint8_t background, const char *user);

void app_notes_ui_show_home(const app_ui_home_t *home);

/* Redraw the visible lists without moving the scroll position. */
void app_notes_ui_refresh_home(void);
void app_notes_ui_refresh_lines(void);

/* A message. Pass NULL to hide a button; with only right set it is centred. */
void app_notes_ui_show_message(const char *title, const char *body, const char *left,
                               const char *right);

/* A note with scrollable text lines and the priority buttons. The middle
 * button (archive or restore) is hidden when middle is NULL. */
void app_notes_ui_show_note(const char *title, const char *meta, uint32_t lines,
                            uint8_t priority, const char *left, const char *middle,
                            const char *right);

void app_notes_ui_show_settings(const char *user, uint8_t accent, uint8_t background,
                                uint16_t rotation_degrees);

/* An empty text field and keyboard. The OK key reports APP_UI_RIGHT. */
esp_gsp_err_t app_notes_ui_show_typing(void);

/* Copy what was typed. A longer text is cut at a character boundary. */
void app_notes_ui_typed(char *out, size_t capacity);

void app_notes_ui_set_priority(uint8_t priority);
void app_notes_ui_set_note_left(const char *text);

#ifdef __cplusplus
}
#endif
