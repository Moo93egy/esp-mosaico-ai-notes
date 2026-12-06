// SPDX-License-Identifier: Apache-2.0
#include "app_todo.h"

#include <string.h>

static bool equals(const char *line, size_t length, const char *word)
{
    return length == strlen(word) && memcmp(line, word, length) == 0;
}

bool app_todo_line(app_todo_scan_t *scan, const char *line, size_t length)
{
    if (equals(line, length, APP_TODO_SECTION)) {
        scan->in_section = true;
        return false;
    }
    if (equals(line, length, APP_TODO_END)) {
        scan->in_section = false;
        return false;
    }
    return scan->in_section && length >= APP_TODO_PREFIX && line[1] == ' ' &&
           (line[0] == APP_TODO_OPEN || line[0] == APP_TODO_DONE);
}

size_t app_todo_count_open(const char *text, size_t length)
{
    app_todo_scan_t scan = {0};
    size_t open = 0;
    size_t start = 0;
    while (start < length) {
        const char *newline = memchr(text + start, '\n', length - start);
        const size_t size = newline ? (size_t)(newline - (text + start)) : length - start;
        if (app_todo_line(&scan, text + start, size) && text[start] == APP_TODO_OPEN) {
            ++open;
        }
        start += size + 1;
    }
    return open;
}
