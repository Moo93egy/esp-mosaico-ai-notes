// SPDX-License-Identifier: Apache-2.0
#include "app_web.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <time.h>

#include "app_notes_store.h"
#include "app_store.h"
#include "app_todo.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_random.h"
#include "mbedtls/platform_util.h"

#define FORM_BYTES   1024
#define MAX_BAD_PINS 5
#define STACK_BYTES  8192

static const char *TAG = "app_web";

static struct {
    httpd_handle_t server;
    app_web_saved_cb_t saved;
    void *ctx;
    char pin[APP_WEB_PIN_BYTES];
    unsigned bad_pins;
} web;

static const char PAGE[] =
    "<!doctype html><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>AI Notes setup</title>"
    "<style>body{font:16px system-ui;max-width:26rem;margin:auto;padding:1rem}"
    "label{display:block;margin:.8rem 0 .2rem}input,select,button{font:inherit;width:100%;"
    "box-sizing:border-box;padding:.5rem}button{margin-top:1rem}</style>"
    "<h1>AI Notes</h1>"
    "<div style='border:2px solid #c60;padding:.6rem;margin:.6rem 0'>"
    "<b>Read before entering your key</b><ul>"
    "<li>This page uses plain <b>HTTP</b>. The PIN only limits who can use the page; it does "
    "<b>not</b> encrypt the key on its way to the board. Use a Wi-Fi network you trust.</li>"
    "<li>The key is stored <b>unencrypted</b> on the board. Anyone who gets the board and "
    "reads its flash could use your API quota or run up charges on your account.</li>"
    "<li>Use a key made only for this board, with a spending limit, and delete it at the "
    "provider if the board is lost. You can also remove it below.</li></ul></div>"
    "<form method=post action=/save>"
    "<label>PIN shown on the board</label><input name=pin inputmode=numeric required>"
    "<label>Provider</label><select name=provider>"
    "<option value=0>Google Gemini API</option><option value=1>OpenRouter</option></select>"
    "<label>API key</label><input name=key type=password autocomplete=off required>"
    "<label>Model (empty = gemini-3.8-flash)</label><input name=model>"
    "<label>Spoken language (empty = detect)</label><input name=language>"
    "<button>Save</button></form>"
    "<h2>Your name</h2><form method=post action=/profile>"
    "<label>PIN</label><input name=pin inputmode=numeric required>"
    "<label>Name shown on the board</label><input name=user maxlength=30>"
    "<button>Save name</button></form>"
    "<h2>Remove the saved key</h2><form method=post action=/forget>"
    "<label>PIN</label><input name=pin inputmode=numeric required>"
    "<button>Remove key from the board</button></form>"
    "<h2>Saved notes</h2><form method=post action=/notes>"
    "<label>PIN</label><input name=pin inputmode=numeric required>"
    "<button>Show notes</button></form>";

static esp_err_t respond(httpd_req_t *request, const char *status, const char *text)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, text);
}

static esp_err_t get_page(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    return httpd_resp_sendstr(request, PAGE);
}

static int hex_digit(char c)
{
    if (isdigit((unsigned char)c)) {
        return c - '0';
    }
    c = (char)tolower((unsigned char)c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* Decode application/x-www-form-urlencoded text in place. */
static bool url_decode(char *text)
{
    char *out = text;
    for (const char *in = text; *in; ++in) {
        if (*in == '+') {
            *out++ = ' ';
        } else if (*in == '%') {
            const int high = hex_digit(in[1]);
            const int low = high >= 0 ? hex_digit(in[2]) : -1;
            if (low < 0 || (high == 0 && low == 0)) {
                return false;
            }
            *out++ = (char)(high * 16 + low);
            in += 2;
        } else {
            *out++ = *in;
        }
    }
    *out = '\0';
    return true;
}

static bool form_value(const char *form, const char *name, char *out, size_t capacity)
{
    return httpd_query_key_value(form, name, out, capacity) == ESP_OK && url_decode(out);
}

static bool only(const char *text, const char *extra)
{
    for (; *text; ++text) {
        if (!isalnum((unsigned char)*text) && !strchr(extra, *text)) {
            return false;
        }
    }
    return true;
}

static void trim(char *text)
{
    char *start = text;
    while (isspace((unsigned char)*start)) {
        ++start;
    }
    size_t length = strlen(start);
    while (length && isspace((unsigned char)start[length - 1])) {
        --length;
    }
    memmove(text, start, length);
    text[length] = '\0';
}

/* Read the whole form into buffer and check the PIN. Sends the error reply itself. */
static bool read_form(httpd_req_t *request, char *form)
{
    if (request->content_len == 0 || request->content_len >= FORM_BYTES) {
        respond(request, "413 Content Too Large", "Form too large.");
        return false;
    }
    size_t got = 0;
    while (got < request->content_len) {
        const int read = httpd_req_recv(request, form + got, request->content_len - got);
        if (read <= 0) {
            return false;
        }
        got += (size_t)read;
    }
    form[got] = '\0';
    if (web.bad_pins >= MAX_BAD_PINS) {
        respond(request, "403 Forbidden", "Locked. Hold the AI button twice for a new PIN.");
        return false;
    }
    char pin[APP_WEB_PIN_BYTES + 1];
    if (!form_value(form, "pin", pin, sizeof(pin)) || strcmp(pin, web.pin) != 0) {
        ++web.bad_pins;
        respond(request, "403 Forbidden", "Wrong PIN.");
        return false;
    }
    return true;
}

static bool parse_settings(const char *form, app_settings_t *out)
{
    char provider[2];
    if (!form_value(form, "provider", provider, sizeof(provider)) ||
            (provider[0] != '0' && provider[0] != '1') ||
            !form_value(form, "key", out->api_key, sizeof(out->api_key))) {
        return false;
    }
    out->provider = provider[0] == '1' ? APP_PROVIDER_OPENROUTER : APP_PROVIDER_GOOGLE;
    if (!form_value(form, "model", out->model, sizeof(out->model))) {
        out->model[0] = '\0';
    }
    if (!form_value(form, "language", out->language, sizeof(out->language))) {
        out->language[0] = '\0';
    }
    trim(out->api_key);
    trim(out->model);
    trim(out->language);
    /* Restrict characters so values are safe in headers, JSON and the prompt. */
    return out->api_key[0] && only(out->api_key, "-_.") && only(out->model, "-_.:/") &&
           only(out->language, " -");
}

static esp_err_t post_save(httpd_req_t *request)
{
    char *form = malloc(FORM_BYTES);
    app_settings_t *settings = calloc(1, sizeof(*settings));
    esp_err_t result = ESP_FAIL;
    if (!form || !settings) {
        result = respond(request, "500 Internal Server Error", "Out of memory.");
    } else if (read_form(request, form)) {
        if (!parse_settings(form, settings)) {
            result = respond(request, "400 Bad Request", "Check the key, model and language.");
        } else if (app_store_save_settings(settings) != ESP_OK) {
            result = respond(request, "500 Internal Server Error", "Could not save.");
        } else {
            result = respond(request, "200 OK", "Saved. Press the AI button and speak.");
            web.saved(web.ctx);
        }
    }
    if (form) {
        mbedtls_platform_zeroize(form, FORM_BYTES);
    }
    if (settings) {
        mbedtls_platform_zeroize(settings, sizeof(*settings));
    }
    free(form);
    free(settings);
    return result;
}

static esp_err_t post_forget(httpd_req_t *request)
{
    char *form = malloc(FORM_BYTES);
    esp_err_t result = ESP_FAIL;
    if (!form) {
        result = respond(request, "500 Internal Server Error", "Out of memory.");
    } else if (read_form(request, form)) {
        if (app_store_clear_settings() != ESP_OK) {
            result = respond(request, "500 Internal Server Error", "Could not remove the key.");
        } else {
            result = respond(request, "200 OK", "The key was removed from the board.");
            web.saved(web.ctx);
        }
    }
    if (form) {
        mbedtls_platform_zeroize(form, FORM_BYTES);
    }
    free(form);
    return result;
}

static esp_err_t post_profile(httpd_req_t *request)
{
    char *form = malloc(FORM_BYTES);
    char encoded[APP_STORE_USER_BYTES * 3];
    esp_err_t result = ESP_FAIL;
    if (!form) {
        result = respond(request, "500 Internal Server Error", "Out of memory.");
    } else if (read_form(request, form)) {
        app_prefs_t prefs;
        app_store_load_prefs(&prefs);
        bool valid = form_value(form, "user", encoded, sizeof(encoded));
        if (valid) {
            trim(encoded);
            valid = strlen(encoded) < sizeof(prefs.user);
        }
        for (const char *c = encoded; valid && *c; ++c) {
            valid = (unsigned char)*c >= 0x20;
        }
        if (!valid) {
            result = respond(request, "400 Bad Request", "Use a shorter name.");
        } else {
            memcpy(prefs.user, encoded, strlen(encoded) + 1);
            if (app_store_save_prefs(&prefs) != ESP_OK) {
                result = respond(request, "500 Internal Server Error", "Could not save.");
            } else {
                result = respond(request, "200 OK", "Name saved.");
                web.saved(web.ctx);
            }
        }
    }
    free(form);
    return result;
}

static esp_err_t send_note(httpd_req_t *request, const app_note_t *note)
{
    char when[32] = "No date";
    if (note->info.created) {
        const time_t created = (time_t)note->info.created;
        struct tm local;
        localtime_r(&created, &local);
        strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &local);
    }
    char head[APP_NOTE_TITLE_BYTES + 64];
    snprintf(head, sizeof(head), "P%u  %s\n%s\n\n", note->info.priority, note->info.title, when);
    esp_err_t err = httpd_resp_sendstr_chunk(request, head);
    app_todo_scan_t scan = {0};
    const char *line = note->text;
    while (err == ESP_OK && *line) {
        const char *newline = strchr(line, '\n');
        size_t length = newline ? (size_t)(newline - line) : strlen(line);
        const char *next = line + length + (newline ? 1 : 0);
        if (app_todo_line(&scan, line, length)) {
            err = httpd_resp_sendstr_chunk(request,
                                           line[0] == APP_TODO_DONE ? "[x] " : "[ ] ");
            line += APP_TODO_PREFIX;
            length -= APP_TODO_PREFIX;
        }
        if (err == ESP_OK && length) {
            err = httpd_resp_send_chunk(request, line, (ssize_t)length);
        }
        if (err == ESP_OK) {
            err = httpd_resp_sendstr_chunk(request, "\n");
        }
        line = next;
    }
    return err == ESP_OK ? httpd_resp_sendstr_chunk(request, "\n\n----------\n\n") : err;
}

static esp_err_t post_notes(httpd_req_t *request)
{
    char *form = malloc(FORM_BYTES);
    app_note_t *note = heap_caps_malloc(sizeof(*note), MALLOC_CAP_SPIRAM);
    app_note_info_t *list = heap_caps_malloc(APP_NOTE_MAX_COUNT * sizeof(*list),
                                             MALLOC_CAP_SPIRAM);
    esp_err_t result = ESP_FAIL;
    if (!form || !note || !list) {
        result = respond(request, "500 Internal Server Error", "Out of memory.");
    } else if (read_form(request, form)) {
        /* Plain text, so note content is never interpreted as markup. */
        httpd_resp_set_type(request, "text/plain; charset=utf-8");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
        size_t count = 0;
        result = app_notes_store_list(list, APP_NOTE_MAX_COUNT, &count);
        for (size_t i = 0; result == ESP_OK && i < count; ++i) {
            if (app_notes_store_read(list[i].id, note) == ESP_OK) {
                result = send_note(request, note);
            }
        }
        if (result == ESP_OK && count == 0) {
            result = httpd_resp_sendstr_chunk(request, "No notes yet.");
        }
        if (result == ESP_OK) {
            result = httpd_resp_sendstr_chunk(request, NULL);
        }
    }
    free(form);
    free(note);
    free(list);
    return result;
}

esp_err_t app_web_start(app_web_saved_cb_t saved, void *ctx, char pin[APP_WEB_PIN_BYTES])
{
    ESP_RETURN_ON_FALSE(saved && pin, ESP_ERR_INVALID_ARG, TAG, "argument");
    ESP_RETURN_ON_FALSE(!web.server, ESP_ERR_INVALID_STATE, TAG, "already running");
    web.saved = saved;
    web.ctx = ctx;
    web.bad_pins = 0;
    snprintf(web.pin, sizeof(web.pin), "%06u", (unsigned)(esp_random() % 1000000u));

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = STACK_BYTES;
    config.lru_purge_enable = true;
    ESP_RETURN_ON_ERROR(httpd_start(&web.server, &config), TAG, "start");
    const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = get_page },
        { .uri = "/save", .method = HTTP_POST, .handler = post_save },
        { .uri = "/notes", .method = HTTP_POST, .handler = post_notes },
        { .uri = "/profile", .method = HTTP_POST, .handler = post_profile },
        { .uri = "/forget", .method = HTTP_POST, .handler = post_forget },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        const esp_err_t err = httpd_register_uri_handler(web.server, &routes[i]);
        if (err != ESP_OK) {
            app_web_stop();
            return err;
        }
    }
    memcpy(pin, web.pin, sizeof(web.pin));
    return ESP_OK;
}

void app_web_stop(void)
{
    if (web.server) {
        httpd_stop(web.server);
        web.server = NULL;
    }
    mbedtls_platform_zeroize(web.pin, sizeof(web.pin));
}
