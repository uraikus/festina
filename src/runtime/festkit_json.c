#include "festkit_json.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void put(FestText *text, const char *data, size_t length)
{
    festrt_append_text(text, data, length);
}

/* Text as a JSON string: quotes, backslashes and control characters are
 * escaped, and every other byte goes out as it is. */
static void put_string(FestText *text, const char *data, uint64_t length)
{
    put(text, "\"", 1);
    uint64_t from = 0;
    for (uint64_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)data[i];
        char escape[8];
        size_t size;
        if (c == '"' || c == '\\') {
            escape[0] = '\\';
            escape[1] = (char)c;
            size = 2;
        } else if (c == '\n' || c == '\r' || c == '\t') {
            escape[0] = '\\';
            escape[1] = c == '\n' ? 'n' : c == '\r' ? 'r' : 't';
            size = 2;
        } else if (c < 0x20) {
            size = (size_t)snprintf(escape, sizeof escape, "\\u%04x", (unsigned)c);
        } else {
            continue;
        }
        put(text, data + from, (size_t)(i - from));
        put(text, escape, size);
        from = i + 1;
    }
    put(text, data + from, (size_t)(length - from));
    put(text, "\"", 1);
}

void festkit_json_group(const FestGroup *group, FestText *text)
{
    put(text, "[", 1);
    for (uint64_t i = 0; i < group->count; i++) {
        char number[64];
        if (i > 0) {
            put(text, ",", 1);
        }
        if (group->item == 1) {
            const FestText *item = (const FestText *)group->items + i;
            put_string(text, item->data, item->length);
        } else if (group->item == 2) {
            int64_t value;
            memcpy(&value, (const char *)group->items + i * 8, sizeof value);
            put(text, number, (size_t)snprintf(number, sizeof number, "%lld", (long long)value));
        } else if (group->item == 3) {
            double value;
            memcpy(&value, (const char *)group->items + i * 8, sizeof value);
            /* JSON has no way to write a number that isn't finite. */
            if (isfinite(value)) {
                put(text, number, festrt_format_decimal(value, number));
            } else {
                put(text, "null", 4);
            }
        } else {
            bool value = ((const unsigned char *)group->items)[i] != 0;
            put(text, value ? "true" : "false", value ? 4 : 5);
        }
    }
    put(text, "]", 1);
}

void festkit_json_print_group(const FestGroup *group)
{
    FestText text = {NULL, 0, 0};
    festkit_json_group(group, &text);
    festrt_print_text(text.data, text.length);
    festrt_text_free(&text);
}
