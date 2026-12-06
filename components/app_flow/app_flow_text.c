// SPDX-License-Identifier: Apache-2.0
#include "app_flow_text.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app_todo.h"

#define LINE_CHARS      33          /* Fits 380 px in the 19 px font. */
#define CLOCK_SET_AFTER 1750000000  /* Earlier times mean no network time yet. */

static size_t character_bytes(const char *text)
{
    size_t bytes = 1;
    while (((unsigned char)text[bytes] & 0xC0) == 0x80) {
        ++bytes;
    }
    return bytes;
}

size_t flow_wrap(const char *text, text_line_t *lines, size_t capacity)
{
    size_t count = 0;
    size_t at = 0;
    app_todo_scan_t scan = {0};
    uint16_t todo = FLOW_NO_TODO;
    bool paragraph = true;
    while (text[at] && count < capacity) {
        bool first = false;
        if (paragraph) {
            todo = FLOW_NO_TODO;
            if (app_todo_line(&scan, text + at, strcspn(text + at, "\n"))) {
                todo = (uint16_t)at;
                first = true;
                at += APP_TODO_PREFIX; /* The box replaces the marker. */
            }
        }
        size_t end = at;
        size_t space = 0;
        for (unsigned chars = 0; text[end] && text[end] != '\n' && chars < LINE_CHARS; ++chars) {
            if (text[end] == ' ') {
                space = end;
            }
            end += character_bytes(text + end);
        }
        size_t next = end;
        paragraph = text[end] == '\n';
        if (text[end] == '\n' || text[end] == ' ') {
            ++next;
        } else if (text[end] && space > at) {
            end = space; /* Break between words. */
            next = space + 1;
        }
        lines[count].start = (uint16_t)at;
        lines[count].bytes = (uint16_t)(end - at);
        lines[count].todo = todo;
        lines[count].first = first;
        ++count;
        at = next;
    }
    return count;
}

int64_t flow_now(void)
{
    const time_t now = time(NULL);
    return now > CLOCK_SET_AFTER ? (int64_t)now : 0;
}

static int day_number(const struct tm *date)
{
    return date->tm_year * 1000 + date->tm_yday;
}

void flow_format_date(int64_t created, char *out, size_t capacity)
{
    static const char *const months[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    };
    if (!created) {
        snprintf(out, capacity, "No date");
        return;
    }
    const time_t then = (time_t)created;
    struct tm date;
    localtime_r(&then, &date);
    const int64_t now = flow_now();
    struct tm today = {0};
    struct tm yesterday = {0};
    if (now) {
        const time_t current = (time_t)now;
        localtime_r(&current, &today);
        yesterday = today;
        yesterday.tm_mday -= 1;
        yesterday.tm_hour = 12;
        yesterday.tm_isdst = -1;
        mktime(&yesterday);
    }
    if (now && day_number(&date) == day_number(&today)) {
        snprintf(out, capacity, "Today %02d:%02d", date.tm_hour, date.tm_min);
    } else if (now && day_number(&date) == day_number(&yesterday)) {
        snprintf(out, capacity, "Yesterday %02d:%02d", date.tm_hour, date.tm_min);
    } else if (now && date.tm_year != today.tm_year) {
        snprintf(out, capacity, "%d %s %d", date.tm_mday, months[date.tm_mon],
                 date.tm_year + 1900);
    } else {
        snprintf(out, capacity, "%d %s %02d:%02d", date.tm_mday, months[date.tm_mon],
                 date.tm_hour, date.tm_min);
    }
}
