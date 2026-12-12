/* The paths of `on route` blocks (specification.md 3.16): whether one is
 * well formed, and whether two have the same shape. Phase 2 and the loader
 * hold every route to the same rules with this. */
#ifndef FESTINA_ROUTES_H
#define FESTINA_ROUTES_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    ROUTE_OK,
    ROUTE_NO_SLASH,    /* it doesn't start with `/` */
    ROUTE_EMPTY_PIECE, /* two slashes with nothing between them */
    ROUTE_BAD_NAME,    /* a parameter whose name isn't a name */
    ROUTE_NAME_TWICE,  /* a parameter named twice */
    ROUTE_BAD_TEXT,    /* a character no path piece can hold */
    ROUTE_SAME_SHAPE   /* an earlier route matches exactly the same paths */
} RouteProblem;

typedef struct {
    char **shapes; /* each route's path with every parameter's name taken out */
    size_t *where; /* what the caller said of each: a line or an instruction */
    size_t count, capacity;
    bool out_of_memory;
} RouteSet;

void routes_init(RouteSet *set);
void routes_free(RouteSet *set);

/* Checks a route's path and adds it. `where` is kept for later routes to
 * name; `*other` gets the `where` of the earlier route for ROUTE_SAME_SHAPE,
 * and `piece`, of 64 bytes, the piece at fault for the name problems. */
RouteProblem routes_add(RouteSet *set, const char *path, size_t length, size_t where,
                        size_t *other, char *piece);

/* The pieces of a route's path, one call for each: sets where the piece
 * starts and how long it is, and returns false after the last. A slash at
 * the very end adds no piece. Start with `*at` as 0. */
bool routes_next_piece(const char *path, size_t length, size_t *at, size_t *start,
                       size_t *piece_length);

#endif
