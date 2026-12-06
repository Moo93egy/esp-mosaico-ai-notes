// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* To-dos are lines in the note text between "To do:" and "Transcript:".
 * The first character holds the state, so ticking never changes the length. */
#define APP_TODO_SECTION    "To do:"
#define APP_TODO_END        "Transcript:"
#define APP_TODO_OPEN       '-'
#define APP_TODO_DONE       '+'
#define APP_TODO_PREFIX     2 /* state character and a space */

/* Zero-initialise before the first line of a text. */
typedef struct {
    bool in_section;
} app_todo_scan_t;

/* Feed every line in order, without its newline. True when the line is a to-do. */
bool app_todo_line(app_todo_scan_t *scan, const char *line, size_t length);

size_t app_todo_count_open(const char *text, size_t length);

#ifdef __cplusplus
}
#endif
