#include "borrows.h"

#include <stdlib.h>

bool borrows_set(Borrows *borrows, uint32_t slot, uint32_t group)
{
    for (size_t i = 0; i < borrows->count; i++) {
        if (borrows->pairs[i][0] == slot) {
            if (group != 0) {
                borrows->pairs[i][1] = group;
            } else {
                borrows->pairs[i][0] = borrows->pairs[borrows->count - 1][0];
                borrows->pairs[i][1] = borrows->pairs[borrows->count - 1][1];
                borrows->count--;
            }
            return true;
        }
    }
    if (group == 0) {
        return true;
    }
    if (borrows->count == borrows->capacity) {
        size_t capacity = borrows->capacity ? borrows->capacity * 2 : 8;
        uint32_t (*pairs)[2] = realloc(borrows->pairs, capacity * sizeof *pairs);
        if (pairs == NULL) {
            return false;
        }
        borrows->pairs = pairs;
        borrows->capacity = capacity;
    }
    borrows->pairs[borrows->count][0] = slot;
    borrows->pairs[borrows->count][1] = group;
    borrows->count++;
    return true;
}

bool borrows_take(Borrows *borrows, uint32_t group, uint32_t *slot)
{
    /* The lowest slot first, so every pass gives them in one order. */
    size_t found = borrows->count;
    for (size_t i = 0; i < borrows->count; i++) {
        if (borrows->pairs[i][1] == group &&
            (found == borrows->count || borrows->pairs[i][0] < borrows->pairs[found][0])) {
            found = i;
        }
    }
    if (found == borrows->count) {
        return false;
    }
    *slot = borrows->pairs[found][0];
    return borrows_set(borrows, *slot, 0);
}

void borrows_free(Borrows *borrows)
{
    free(borrows->pairs);
    borrows->pairs = NULL;
    borrows->count = 0;
    borrows->capacity = 0;
}
