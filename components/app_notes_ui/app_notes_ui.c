// SPDX-License-Identifier: Apache-2.0
#include "app_notes_ui.h"

#include <stdio.h>

/* The keyboard is attached by numeric action and bind ids. */
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"

#define LINE_BYTES 192
#define TYPED_BYTES 120

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* Keep the colour tables in step with ui/make_scene.py. */
static const uint16_t s_badges[] = {
    RGB565(0xE5, 0x48, 0x4D), RGB565(0xF5, 0xA5, 0x24), RGB565(0x8B, 0x8B, 0x90),
};
static const uint16_t s_accents[APP_UI_COLOR_COUNT] = {
    RGB565(0xFF, 0x4C, 0x01), RGB565(0x3B, 0x82, 0xF6), RGB565(0x22, 0xC5, 0x5E),
    RGB565(0xA8, 0x55, 0xF7), RGB565(0xEC, 0x48, 0x99),
};
static const uint16_t s_backgrounds[APP_UI_COLOR_COUNT] = {
    RGB565(0x00, 0x00, 0x00), RGB565(0x0B, 0x15, 0x30), RGB565(0x08, 0x21, 0x0F),
    RGB565(0x20, 0x20, 0x24), RGB565(0x22, 0x0C, 0x26),
};

#define TAB_IDLE RGB565(0x34, 0x34, 0x3A)
#define BOX_OPEN RGB565(0x6A, 0x6A, 0x72)
#define BOX_DONE RGB565(0x46, 0xC2, 0x6A)

/* Written once in start, before any callback can run; colours change later. */
static struct {
    esp_gsp_handle_t ui;
    app_ui_callbacks_t callbacks;
    esp_gsp_list_t notes;
    esp_gsp_list_t lines;
    esp_gsp_list_t todos;
    volatile uint16_t accent;
    volatile uint16_t background;
} view;

static uint8_t clamp_priority(uint8_t priority)
{
    return priority >= 1 && priority <= 3 ? priority : 2;
}

static gsp_err_t bind_note(esp_gsp_handle_t ui, esp_gsp_row_t row, uint32_t index, void *unused)
{
    (void)unused;
    app_ui_row_t note = {0};
    if (!view.callbacks.row(index, &note, view.callbacks.ctx)) {
        note.title[0] = '\0';
        note.date[0] = '\0';
    }
    const uint8_t priority = clamp_priority(note.priority);
    const char badge[3] = {'P', (char)('0' + priority), '\0'};
    gsp_notes_note_row_row_set_row_badge_color(ui, row, s_badges[priority - 1]);
    gsp_notes_note_row_row_set_row_priority_text(ui, row, badge);
    gsp_notes_note_row_row_set_row_title_text(ui, row, note.title);
    gsp_notes_note_row_row_set_row_date_text(ui, row, note.date);
    return GSP_OK;
}

static gsp_err_t bind_line(esp_gsp_handle_t ui, esp_gsp_row_t row, uint32_t index, void *unused)
{
    (void)unused;
    char text[LINE_BYTES] = "";
    app_ui_line_t kind = APP_UI_TEXT;
    if (!view.callbacks.line(index, text, sizeof(text), &kind, view.callbacks.ctx)) {
        text[0] = '\0';
    }
    /* A box in the background colour is invisible. */
    gsp_notes_line_row_row_set_line_box_color(ui, row, kind == APP_UI_TODO_OPEN ? BOX_OPEN :
                                              kind == APP_UI_TODO_DONE ? BOX_DONE :
                                              view.background);
    gsp_notes_line_row_row_set_line_mark_text(ui, row,
                                              kind == APP_UI_TODO_DONE ? "\xE2\x9C\x93" : "");
    gsp_notes_line_row_row_set_line_text_text(ui, row, text);
    return GSP_OK;
}

static gsp_err_t bind_todo(esp_gsp_handle_t ui, esp_gsp_row_t row, uint32_t index, void *unused)
{
    (void)unused;
    app_ui_todo_t todo = {0};
    if (!view.callbacks.todo(index, &todo, view.callbacks.ctx)) {
        todo.text[0] = '\0';
        todo.sub[0] = '\0';
    }
    gsp_notes_todo_row_row_set_todo_box_color(ui, row, todo.done ? BOX_DONE : BOX_OPEN);
    gsp_notes_todo_row_row_set_todo_mark_text(ui, row, todo.done ? "\xE2\x9C\x93" : "");
    gsp_notes_todo_row_row_set_todo_text_text(ui, row, todo.text);
    gsp_notes_todo_row_row_set_todo_sub_text(ui, row, todo.sub);
    return GSP_OK;
}

static void send(app_ui_event_t event, uint32_t value)
{
    view.callbacks.event(event, value, view.callbacks.ctx);
}

typedef struct {
    bool (*matches)(const esp_gsp_event_t *event);
    app_ui_event_t event;
    uint8_t value;
} button_t;

static const button_t s_buttons[] = {
    { gsp_notes_event_is_talk, APP_UI_TALK, 0 },
    { gsp_notes_event_is_settings, APP_UI_SETTINGS, 0 },
    { gsp_notes_event_is_left, APP_UI_LEFT, 0 },
    { gsp_notes_event_is_right, APP_UI_RIGHT, 0 },
    { gsp_notes_event_is_sort, APP_UI_SORT, 0 },
    { gsp_notes_event_is_rotate, APP_UI_ROTATE, 0 },
    { gsp_notes_event_is_web, APP_UI_WEB, 0 },
    { gsp_notes_event_is_back, APP_UI_BACK, 0 },
    { gsp_notes_event_is_type, APP_UI_TYPE, 0 },
    { gsp_notes_event_is_speak, APP_UI_SPEAK, 0 },
    { gsp_notes_event_is_archive, APP_UI_ARCHIVE, 0 },
    { gsp_notes_event_is_keys_key, APP_UI_RIGHT, 0 }, /* only OK arrives */
    { gsp_notes_event_is_tab_notes, APP_UI_TAB, APP_UI_TAB_NOTES },
    { gsp_notes_event_is_tab_todo, APP_UI_TAB, APP_UI_TAB_TODO },
    { gsp_notes_event_is_tab_done, APP_UI_TAB, APP_UI_TAB_DONE },
    { gsp_notes_event_is_show_active, APP_UI_TAB, APP_UI_TAB_NOTES },
    { gsp_notes_event_is_show_archived, APP_UI_TAB, APP_UI_TAB_ARCHIVE },
    { gsp_notes_event_is_p1, APP_UI_PRIORITY, 1 },
    { gsp_notes_event_is_p2, APP_UI_PRIORITY, 2 },
    { gsp_notes_event_is_p3, APP_UI_PRIORITY, 3 },
    { gsp_notes_event_is_accent0, APP_UI_ACCENT, 0 },
    { gsp_notes_event_is_accent1, APP_UI_ACCENT, 1 },
    { gsp_notes_event_is_accent2, APP_UI_ACCENT, 2 },
    { gsp_notes_event_is_accent3, APP_UI_ACCENT, 3 },
    { gsp_notes_event_is_accent4, APP_UI_ACCENT, 4 },
    { gsp_notes_event_is_shade0, APP_UI_BACKGROUND, 0 },
    { gsp_notes_event_is_shade1, APP_UI_BACKGROUND, 1 },
    { gsp_notes_event_is_shade2, APP_UI_BACKGROUND, 2 },
    { gsp_notes_event_is_shade3, APP_UI_BACKGROUND, 3 },
    { gsp_notes_event_is_shade4, APP_UI_BACKGROUND, 4 },
};

static void on_event(esp_gsp_handle_t ui, const esp_gsp_event_t *event, void *unused)
{
    (void)ui;
    (void)unused;
    if (gsp_notes_event_is_open(event)) {
        send(APP_UI_OPEN, event->item);
    } else if (gsp_notes_event_is_toggle(event)) {
        send(APP_UI_TODO, event->item);
    } else if (gsp_notes_event_is_line(event)) {
        send(APP_UI_LINE, event->item);
    } else {
        for (size_t i = 0; i < sizeof(s_buttons) / sizeof(s_buttons[0]); ++i) {
            if (s_buttons[i].matches(event)) {
                send(s_buttons[i].event, s_buttons[i].value);
                return;
            }
        }
    }
}

void app_notes_ui_configure(esp_gsp_config_t *config)
{
    config->directories = gsp_bundle_component_directories(&config->directory_count);
}

esp_gsp_err_t app_notes_ui_start(esp_gsp_handle_t ui, const app_ui_callbacks_t *callbacks)
{
    if (!ui || view.ui || !callbacks || !callbacks->event || !callbacks->row ||
            !callbacks->line || !callbacks->todo) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    view.ui = ui;
    view.callbacks = *callbacks;
    view.accent = s_accents[0];
    view.background = s_backgrounds[0];
    const esp_gsp_err_t err = esp_gsp_on_event(ui, on_event, NULL);
    if (err != ESP_GSP_OK) {
        return err;
    }
    view.notes = gsp_notes_notes_bind(ui, bind_note, NULL);
    view.lines = gsp_notes_lines_bind(ui, bind_line, NULL);
    view.todos = gsp_notes_todos_bind(ui, bind_todo, NULL);
    return view.notes != ESP_GSP_LIST_NONE && view.lines != ESP_GSP_LIST_NONE &&
           view.todos != ESP_GSP_LIST_NONE
           ? ESP_GSP_OK : ESP_GSP_ERR_NO_MEM;
}

void app_notes_ui_set_theme(uint8_t accent, uint8_t background, const char *user)
{
    view.accent = s_accents[accent < APP_UI_COLOR_COUNT ? accent : 0];
    view.background = s_backgrounds[background < APP_UI_COLOR_COUNT ? background : 0];
    gsp_notes_backdrop_set_color(view.ui, view.background);
    gsp_notes_talk_tint_set_color(view.ui, view.accent);
    gsp_notes_right_tint_set_color(view.ui, view.accent);
    gsp_notes_solo_tint_set_color(view.ui, view.accent);
    gsp_notes_view_tint_set_color(view.ui, view.accent);
    gsp_notes_back_tint_set_color(view.ui, view.accent);
    gsp_notes_speak_tint_set_color(view.ui, view.accent);
    gsp_notes_add_tint_set_color(view.ui, view.accent);
    gsp_notes_user_name_set_text(view.ui, user ? user : "");
}

/* One screen at a time. Every list container is set on each change, because a
 * list only stops drawing when its direct parent is hidden. */
static void show_screen(bool home, bool notes, bool todos, bool message, bool note,
                        bool settings)
{
    gsp_notes_typing_page_set_visible(view.ui, false);
    gsp_notes_home_set_visible(view.ui, home);
    gsp_notes_notes_page_set_visible(view.ui, notes);
    gsp_notes_todo_page_set_visible(view.ui, todos);
    gsp_notes_message_set_visible(view.ui, message);
    gsp_notes_view_set_visible(view.ui, note);
    gsp_notes_settings_page_set_visible(view.ui, settings);
}

void app_notes_ui_refresh_lines(void)
{
    gsp_notes_lines_refresh(view.ui, view.lines);
}

void app_notes_ui_refresh_home(void)
{
    gsp_notes_notes_refresh(view.ui, view.notes);
    gsp_notes_todos_refresh(view.ui, view.todos);
}

void app_notes_ui_show_home(const app_ui_home_t *home)
{
    char tab[24] = "To do";
    if (home->open_todos) {
        snprintf(tab, sizeof(tab), "To do %u", (unsigned)home->open_todos);
    }
    gsp_notes_todo_tab_text_set_text(view.ui, tab);
    gsp_notes_sort_text_set_text(view.ui, home->by_priority ? "Priority" : "Date");
    const bool archived = home->tab == APP_UI_TAB_ARCHIVE;
    gsp_notes_tab0_set_color(view.ui, home->tab == APP_UI_TAB_NOTES || archived ? view.accent :
                                      TAB_IDLE);
    gsp_notes_sw0_set_color(view.ui, home->tab == APP_UI_TAB_NOTES ? view.accent : TAB_IDLE);
    gsp_notes_sw1_set_color(view.ui, archived ? view.accent : TAB_IDLE);
    gsp_notes_tab1_set_color(view.ui, home->tab == APP_UI_TAB_TODO ? view.accent : TAB_IDLE);
    gsp_notes_tab2_set_color(view.ui, home->tab == APP_UI_TAB_DONE ? view.accent : TAB_IDLE);
    const bool notes = home->tab == APP_UI_TAB_NOTES || archived;
    gsp_notes_notes_switch_set_visible(view.ui, notes);
    const bool todo = home->tab == APP_UI_TAB_TODO;
    gsp_notes_bar_notes_set_visible(view.ui, !todo);
    gsp_notes_bar_todo_set_visible(view.ui, todo);
    gsp_notes_empty_set_visible(view.ui, home->notes == 0 && home->tab == APP_UI_TAB_NOTES);
    gsp_notes_empty_archive_set_visible(view.ui, home->notes == 0 &&
                                        home->tab == APP_UI_TAB_ARCHIVE);
    gsp_notes_empty_todo_set_visible(view.ui, home->todos == 0);
    show_screen(true, notes, !notes, false, false, false);
    gsp_notes_notes_set_total(view.ui, view.notes, home->notes);
    gsp_notes_todos_set_total(view.ui, view.todos, home->todos);
    app_notes_ui_refresh_home();
}

void app_notes_ui_show_message(const char *title, const char *body, const char *left,
                               const char *right)
{
    gsp_notes_message_title_set_text(view.ui, title);
    gsp_notes_message_body_set_text(view.ui, body);
    gsp_notes_message_left_set_visible(view.ui, left != NULL);
    gsp_notes_message_right_set_visible(view.ui, left && right);
    gsp_notes_message_solo_set_visible(view.ui, !left && right);
    /* Blank the labels of hidden buttons too. */
    gsp_notes_message_left_text_set_text(view.ui, left ? left : "");
    gsp_notes_message_right_text_set_text(view.ui, left && right ? right : "");
    gsp_notes_message_solo_text_set_text(view.ui, !left && right ? right : "");
    show_screen(false, false, false, true, false, false);
}

esp_gsp_err_t app_notes_ui_show_typing(void)
{
    show_screen(false, false, false, false, false, false);
    gsp_notes_typing_page_set_visible(view.ui, true);
    gsp_notes_typed_set_text(view.ui, "");
    /* Attaching again starts with an empty edit buffer. */
    esp_gsp_keyboard_attach(view.ui, ESP_GSP_KEYBOARD_NONE, GSP_NOTES_BIND_TYPED);
    return esp_gsp_keyboard_attach_ex(view.ui, GSP_NOTES_ACT_ID_KEYS_KEY, GSP_NOTES_BIND_TYPED,
                                      TYPED_BYTES);
}

void app_notes_ui_typed(char *out, size_t capacity)
{
    out[0] = '\0';
    const esp_gsp_err_t err = esp_gsp_keyboard_text(view.ui, out, capacity);
    if (err != ESP_GSP_OK && err != ESP_ERR_INVALID_SIZE) {
        out[0] = '\0';
    }
}

void app_notes_ui_set_priority(uint8_t priority)
{
    priority = clamp_priority(priority);
    gsp_notes_ring1_set_visible(view.ui, priority == 1);
    gsp_notes_ring2_set_visible(view.ui, priority == 2);
    gsp_notes_ring3_set_visible(view.ui, priority == 3);
}

void app_notes_ui_set_note_left(const char *text)
{
    gsp_notes_view_left_text_set_text(view.ui, text);
}

void app_notes_ui_show_note(const char *title, const char *meta, uint32_t lines,
                            uint8_t priority, const char *left, const char *middle,
                            const char *right)
{
    gsp_notes_view_mid_set_visible(view.ui, middle != NULL);
    gsp_notes_view_mid_text_set_text(view.ui, middle ? middle : "");
    gsp_notes_view_title_set_text(view.ui, title);
    gsp_notes_view_meta_set_text(view.ui, meta);
    gsp_notes_view_left_text_set_text(view.ui, left);
    gsp_notes_view_right_text_set_text(view.ui, right);
    app_notes_ui_set_priority(priority);
    show_screen(false, false, false, false, true, false);
    /* Emptying first returns the scroll position to the top. */
    gsp_notes_lines_set_total(view.ui, view.lines, 0);
    gsp_notes_lines_set_total(view.ui, view.lines, lines);
    gsp_notes_lines_refresh(view.ui, view.lines);
}

void app_notes_ui_show_settings(const char *user, uint8_t accent, uint8_t background,
                                uint16_t rotation_degrees)
{
    static esp_gsp_err_t (*const accent_rings[APP_UI_COLOR_COUNT])(esp_gsp_handle_t, bool) = {
        gsp_notes_accent_ring0_set_visible, gsp_notes_accent_ring1_set_visible,
        gsp_notes_accent_ring2_set_visible, gsp_notes_accent_ring3_set_visible,
        gsp_notes_accent_ring4_set_visible,
    };
    static esp_gsp_err_t (*const shade_rings[APP_UI_COLOR_COUNT])(esp_gsp_handle_t, bool) = {
        gsp_notes_shade_ring0_set_visible, gsp_notes_shade_ring1_set_visible,
        gsp_notes_shade_ring2_set_visible, gsp_notes_shade_ring3_set_visible,
        gsp_notes_shade_ring4_set_visible,
    };
    char text[96];
    snprintf(text, sizeof(text), "Name: %s", user && user[0] ? user : "set on web page");
    gsp_notes_settings_user_set_text(view.ui, text);
    snprintf(text, sizeof(text), "Rotate: %u\xC2\xB0", (unsigned)rotation_degrees);
    gsp_notes_rotate_text_set_text(view.ui, text);
    for (unsigned i = 0; i < APP_UI_COLOR_COUNT; ++i) {
        accent_rings[i](view.ui, i == accent);
        shade_rings[i](view.ui, i == background);
    }
    show_screen(false, false, false, false, false, true);
}
