// Copyright 2015-2016 Espressif Systems (Shanghai) PTE LTD
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at

//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <ctype.h>
#include <stdio.h>

#include "esp_log.h"

#define BYTES_PER_LINE 16

void esp_log_buffer_hex_internal(const char *tag, const void *buffer, uint16_t buff_len, esp_log_level_t level)
{
    const uint8_t *data = buffer;
    char line[BYTES_PER_LINE * 3 + 1];

    for (int i = 0; i < buff_len; i += BYTES_PER_LINE) {
        char *p = line;

        for (int j = i; j < i + BYTES_PER_LINE && j < buff_len; j++)
            p += sprintf(p, "%02x ", data[j]);

        ESP_LOG_LEVEL(level, tag, "%s", line);
    }
}

void esp_log_buffer_char_internal(const char *tag, const void *buffer, uint16_t buff_len, esp_log_level_t level)
{
    const char *data = buffer;
    char line[BYTES_PER_LINE + 1];

    for (int i = 0; i < buff_len; i += BYTES_PER_LINE) {
        int n = 0;

        for (int j = i; j < i + BYTES_PER_LINE && j < buff_len; j++)
            line[n++] = data[j];

        line[n] = '\0';
        ESP_LOG_LEVEL(level, tag, "%s", line);
    }
}

void esp_log_buffer_hexdump_internal(const char *tag, const void *buffer, uint16_t buff_len, esp_log_level_t level)
{
    const uint8_t *data = buffer;
    /* "0x12345678 ", hex bytes with a space before each group of 8, "  |", text, "|" and the terminator */
    char line[11 + 2 + BYTES_PER_LINE * 3 + 3 + BYTES_PER_LINE + 1 + 1];

    for (int i = 0; i < buff_len; i += BYTES_PER_LINE) {
        char *p = line + sprintf(line, "%p ", &data[i]);

        for (int j = 0; j < BYTES_PER_LINE; j++) {
            if (j % 8 == 0)
                *p++ = ' ';

            if (i + j < buff_len)
                p += sprintf(p, " %02x", data[i + j]);
            else
                p += sprintf(p, "   ");
        }

        p += sprintf(p, "  |");

        for (int j = i; j < i + BYTES_PER_LINE && j < buff_len; j++)
            *p++ = isprint(data[j]) ? data[j] : '.';

        *p++ = '|';
        *p = '\0';
        ESP_LOG_LEVEL(level, tag, "%s", line);
    }
}
