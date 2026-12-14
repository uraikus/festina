/* Block structure: `if`, `else`, `while`, `start` and `end`, one-line and
 * block forms alike (specification.md 3.10 and 3.12). Every pass that reads
 * source feeds its lines to a tracker and gets back the same events, in the
 * order FNB stores them (5.6). */
#ifndef FESTINA_BLOCKS_H
#define FESTINA_BLOCKS_H

#include <stdbool.h>
#include <stddef.h>

#include "diag.h"
#include "lexer.h"

typedef enum {
    BLOCK_IF,        /* an `if`; from..to are its condition's tokens */
    BLOCK_ELSE,      /* the `else` of the innermost open `if` */
    BLOCK_WHILE,     /* a `while`; from..to are its condition's tokens */
    BLOCK_FOR,       /* a `for each`; from..to are the tokens between it and `do` */
    BLOCK_NONBLOCKING, /* `without blocking`; from..to is its label's token, if any */
    BLOCK_ATTEMPT,   /* `attempt`; from..to is its label's token, if any */
    BLOCK_REQUEST,   /* `on request start` */
    BLOCK_ERROR,     /* `on error start` */
    BLOCK_ROUTE,     /* `on route <path> start`; from..to is the path's token */
    BLOCK_OTHER,     /* a block this build can't compile yet, such as `on route … start` */
    BLOCK_STATEMENT, /* a statement that starts at tokens[from] */
    BLOCK_END_LINE,  /* an `end` line, as written; closes nothing by itself */
    BLOCK_CLOSE_IF,  /* an `if`, with any `else`, is complete */
    BLOCK_CLOSE_WHILE,
    BLOCK_CLOSE_FOR,
    BLOCK_CLOSE_NONBLOCKING,
    BLOCK_CLOSE_ATTEMPT,
    BLOCK_CLOSE_REQUEST,
    BLOCK_CLOSE_ERROR,
    BLOCK_CLOSE_ROUTE,
    BLOCK_CLOSE_OTHER
} BlockEventKind;

typedef struct {
    BlockEventKind kind;
    size_t line;    /* the line the event belongs to; for a close, the line
                       where the block ended */
    size_t from, to;
    bool starts;    /* BLOCK_IF, BLOCK_ELSE, BLOCK_WHILE, BLOCK_NONBLOCKING: followed
                       by `start` */
} BlockEvent;

typedef struct BlockFrame BlockFrame;

typedef struct {
    const char *file;
    Diagnostics *out; /* NULL to check nothing and report nothing */
    BlockFrame *frames;
    size_t frame_count, frame_capacity;
    bool pending_if; /* the innermost frame is an `if` whose `else` may follow */
    BlockEvent *events;
    size_t event_count, event_capacity;
    bool out_of_memory;
} BlockTracker;

void blocks_init(BlockTracker *tracker, const char *file, Diagnostics *out);
void blocks_free(BlockTracker *tracker);

/* Reads one statement line, which has at least one token and is no comment
 * and no line of a block quote. Its events are in tracker->events. */
void blocks_line(BlockTracker *tracker, size_t line_number, const char *line,
                 const Token *tokens, size_t count);

/* Closes what is still open where the file ends; events as above. */
void blocks_finish(BlockTracker *tracker);

#endif
