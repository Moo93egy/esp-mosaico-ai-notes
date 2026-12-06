// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FLOW_NO_TODO UINT16_MAX

typedef struct {
    uint16_t start; /* byte offset into the text */
    uint16_t bytes;
    uint16_t todo;  /* byte offset of the to-do state character, or FLOW_NO_TODO */
    bool first;     /* first screen line of that to-do */
} text_line_t;

/* Wrap UTF-8 text into screen lines. Returns the number of lines written. */
size_t flow_wrap(const char *text, text_line_t *lines, size_t capacity);

/* "Today 14:20", "Yesterday 18:41", "3 Dec 14:20", or "No date" for 0. */
void flow_format_date(int64_t created, char *out, size_t capacity);

/* Unix time, or 0 while the clock has not been set from the network. */
int64_t flow_now(void);
