#include "routes.h"

#include <stdlib.h>
#include <string.h>

void routes_init(RouteSet *set)
{
    memset(set, 0, sizeof *set);
}

void routes_free(RouteSet *set)
{
    for (size_t i = 0; i < set->count; i++) {
        free(set->shapes[i]);
    }
    free(set->shapes);
    free(set->where);
    routes_init(set);
}

bool routes_next_piece(const char *path, size_t length, size_t *at, size_t *start,
                       size_t *piece_length)
{
    if (*at == 0) {
        *at = 1; /* past the slash every path starts with */
    }
    if (*at >= length) {
        return false; /* the end, or a last slash with nothing after it */
    }
    size_t end = *at;
    while (end < length && path[end] != '/') {
        end++;
    }
    *start = *at;
    *piece_length = end - *at;
    *at = end + 1;
    return true;
}

static bool name_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool name_char(char c)
{
    return name_start(c) || (c >= '0' && c <= '9') || c == '_';
}

RouteProblem routes_add(RouteSet *set, const char *path, size_t length, size_t where,
                        size_t *other, char *piece)
{
    piece[0] = '\0';
    if (length == 0 || path[0] != '/') {
        return ROUTE_NO_SLASH;
    }
    char *shape = malloc(length + 2);
    if (shape == NULL) {
        set->out_of_memory = true;
        return ROUTE_OK;
    }
    size_t made = 0, at = 0, start, size;
    RouteProblem problem = ROUTE_OK;
    while (problem == ROUTE_OK && routes_next_piece(path, length, &at, &start, &size)) {
        const char *text = path + start;
        size_t shown = size < 63 ? size : 63;
        memcpy(piece, text, shown);
        piece[shown] = '\0';
        shape[made++] = '/';
        if (size == 0) {
            problem = ROUTE_EMPTY_PIECE;
        } else if (text[0] == ':') {
            bool named = size > 1 && name_start(text[1]);
            for (size_t i = 2; named && i < size; i++) {
                named = name_char(text[i]);
            }
            if (!named) {
                problem = ROUTE_BAD_NAME;
                break;
            }
            /* The same name earlier in this path? */
            size_t before = 0, earlier, earlier_size;
            while (routes_next_piece(path, start, &before, &earlier, &earlier_size)) {
                if (earlier_size == size && memcmp(path + earlier, text, size) == 0) {
                    problem = ROUTE_NAME_TWICE;
                }
            }
            shape[made++] = ':';
        } else {
            for (size_t i = 0; i < size; i++) {
                unsigned char c = (unsigned char)text[i];
                if (c < 0x20 || c == 0x7F || c == '?' || c == '#') {
                    problem = ROUTE_BAD_TEXT;
                }
            }
            memcpy(shape + made, text, size);
            made += size;
        }
    }
    shape[made] = '\0';
    for (size_t i = 0; problem == ROUTE_OK && i < set->count; i++) {
        if (strcmp(set->shapes[i], shape) == 0) {
            *other = set->where[i];
            problem = ROUTE_SAME_SHAPE;
        }
    }
    if (problem != ROUTE_OK) {
        free(shape);
        return problem;
    }
    if (set->count == set->capacity) {
        size_t capacity = set->capacity ? set->capacity * 2 : 8;
        char **shapes = realloc(set->shapes, capacity * sizeof *shapes);
        size_t *places = shapes != NULL ? realloc(set->where, capacity * sizeof *places) : NULL;
        if (shapes != NULL) {
            set->shapes = shapes;
        }
        if (places == NULL) {
            set->out_of_memory = true;
            free(shape);
            return ROUTE_OK;
        }
        set->where = places;
        set->capacity = capacity;
    }
    set->shapes[set->count] = shape;
    set->where[set->count++] = where;
    return ROUTE_OK;
}
