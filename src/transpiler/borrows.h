/* Which thing slots refer to a thing that a group holds (specification.md
 * 3.19): after `set $first from index 1 of $users` or `add $user to
 * $users`, the slot shows the group's thing. When the group is freed,
 * those slots are freed with it. Each pass that follows a program keeps
 * one of these, so all of them agree on which slots those are. */
#ifndef FESTINA_BORROWS_H
#define FESTINA_BORROWS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t (*pairs)[2]; /* a slot, and the group whose thing it shows */
    size_t count;
    size_t capacity;
} Borrows;

/* Notes that `slot` shows a thing of `group`, in place of what was noted
 * for it before; with 0 for the group, that it shows none. Returns false
 * when memory ran out. */
bool borrows_set(Borrows *borrows, uint32_t slot, uint32_t group);

/* Takes one slot that shows a thing of `group` off the list and gives it;
 * false when no slot is left. */
bool borrows_take(Borrows *borrows, uint32_t group, uint32_t *slot);

void borrows_free(Borrows *borrows);

#endif
