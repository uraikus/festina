#include "blocks.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "registry.h"

typedef enum {
    FRAME_IF,
    FRAME_ELSE,
    FRAME_WHILE,
    FRAME_FOR,
    FRAME_NONBLOCKING,
    FRAME_ATTEMPT,
    FRAME_REQUEST,
    FRAME_ERROR,
    FRAME_ROUTE,
    FRAME_OTHER
} FrameKind;

struct BlockFrame {
    FrameKind kind;
    bool block;       /* opened with `start`, and waiting for its `end` */
    bool waits_child; /* a one-line `else` whose statement is an `if` */
    bool loose;       /* its `start` was wrong, so any `end` closes it */
    size_t line;      /* where it opened */
    size_t last_line; /* where its latest part ended */
    char label[64];   /* lowercase; empty for none */
    char written[64]; /* the label as written */
};

void blocks_init(BlockTracker *tracker, const char *file, Diagnostics *out)
{
    memset(tracker, 0, sizeof *tracker);
    tracker->file = file;
    tracker->out = out;
}

void blocks_free(BlockTracker *tracker)
{
    free(tracker->frames);
    free(tracker->events);
    tracker->frames = NULL;
    tracker->events = NULL;
    tracker->frame_count = tracker->frame_capacity = 0;
    tracker->event_count = tracker->event_capacity = 0;
}

static void event(BlockTracker *t, BlockEventKind kind, size_t line, size_t from, size_t to,
                  bool starts)
{
    if (t->event_count == t->event_capacity) {
        size_t capacity = t->event_capacity ? t->event_capacity * 2 : 8;
        BlockEvent *events = realloc(t->events, capacity * sizeof *events);
        if (events == NULL) {
            t->out_of_memory = true;
            return;
        }
        t->events = events;
        t->event_capacity = capacity;
    }
    t->events[t->event_count++] = (BlockEvent){kind, line, from, to, starts};
}

static BlockFrame *push(BlockTracker *t, FrameKind kind, size_t line)
{
    if (t->frame_count == t->frame_capacity) {
        size_t capacity = t->frame_capacity ? t->frame_capacity * 2 : 8;
        BlockFrame *frames = realloc(t->frames, capacity * sizeof *frames);
        if (frames == NULL) {
            t->out_of_memory = true;
            return NULL;
        }
        t->frames = frames;
        t->frame_capacity = capacity;
    }
    BlockFrame *frame = &t->frames[t->frame_count++];
    memset(frame, 0, sizeof *frame);
    frame->kind = kind;
    frame->line = line;
    frame->last_line = line;
    return frame;
}

static BlockFrame *top(BlockTracker *t)
{
    return t->frame_count > 0 ? &t->frames[t->frame_count - 1] : NULL;
}

/* Closes the innermost frame, and with it every one-line `else` that was
 * waiting for the `if` it holds. */
static void close_top(BlockTracker *t, size_t line)
{
    for (;;) {
        BlockFrame *frame = top(t);
        if (frame == NULL) {
            return;
        }
        event(t,
              frame->kind == FRAME_WHILE         ? BLOCK_CLOSE_WHILE
              : frame->kind == FRAME_FOR         ? BLOCK_CLOSE_FOR
              : frame->kind == FRAME_NONBLOCKING ? BLOCK_CLOSE_NONBLOCKING
              : frame->kind == FRAME_ATTEMPT     ? BLOCK_CLOSE_ATTEMPT
              : frame->kind == FRAME_REQUEST     ? BLOCK_CLOSE_REQUEST
              : frame->kind == FRAME_ERROR       ? BLOCK_CLOSE_ERROR
              : frame->kind == FRAME_ROUTE       ? BLOCK_CLOSE_ROUTE
              : frame->kind == FRAME_OTHER       ? BLOCK_CLOSE_OTHER
                                                 : BLOCK_CLOSE_IF,
              line, 0, 0, false);
        t->frame_count--;
        frame = top(t);
        if (frame == NULL || !frame->waits_child) {
            return;
        }
    }
}

/* An `if` whose `then` part has ended: its `else` may follow. */
static void part_ended(BlockTracker *t, size_t line)
{
    BlockFrame *frame = top(t);
    if (frame == NULL) {
        return;
    }
    frame->last_line = line;
    frame->block = false;
    if (frame->kind == FRAME_IF) {
        t->pending_if = true;
    } else {
        close_top(t, line);
    }
}

static void resolve_pending(BlockTracker *t)
{
    BlockFrame *frame = top(t);
    if (t->pending_if && frame != NULL) {
        close_top(t, frame->last_line);
    }
    t->pending_if = false;
}

static void report(BlockTracker *t, size_t line, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

static void report(BlockTracker *t, size_t line, const char *format, ...)
{
    if (t->out == NULL) {
        return;
    }
    char message[256];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);
    diagnostics_add(t->out, t->file, line, "%s", message);
}

static const char *const connectors[] = {"as", "to",   "from",  "file",  "then", "do",
                                         "by", "with", "block", "quote", "of",   "in"};

/* Reads what follows `start` at tokens[at]: nothing, or one label. */
static void read_start(BlockTracker *t, BlockFrame *frame, size_t line_number, const char *line,
                       const Token *tokens, size_t count, size_t at)
{
    frame->block = true;
    frame->loose = false;
    frame->line = line_number; /* an `else start` is a block of its own */
    frame->label[0] = '\0';
    frame->written[0] = '\0';
    if (at + 1 >= count) {
        return;
    }
    if (count - at > 2) {
        frame->loose = true;
        report(t, line_number, "\"start\" takes one label at most.");
        return;
    }
    const Token *label = &tokens[at + 1];
    const char *text = line + label->start;
    size_t length = label->length < sizeof frame->label - 1 ? label->length
                                                            : sizeof frame->label - 1;
    memcpy(frame->written, text, length);
    frame->written[length] = '\0';
    for (size_t i = 0; i < length; i++) {
        char c = text[i];
        frame->label[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    frame->label[length] = '\0';

    bool word = label->kind == TOKEN_WORD && label->length < sizeof frame->label;
    for (size_t i = 0; word && i < label->length; i++) {
        char c = frame->label[i];
        word = (c >= 'a' && c <= 'z') || c == '_' || (i > 0 && c >= '0' && c <= '9');
    }
    KeywordMatch match;
    bool reserved = word && registry_match(line, tokens, count, at + 1, &match);
    for (size_t i = 0; word && !reserved && i < sizeof connectors / sizeof connectors[0]; i++) {
        reserved = strcmp(frame->label, connectors[i]) == 0;
    }
    if (!word || reserved || strcmp(frame->label, "start") == 0) {
        frame->loose = true;
        char shown[80];
        snprintf(shown, sizeof shown, "%.*s", (int)(label->length < 64 ? label->length : 64),
                 text);
        report(t, line_number, "\"%s\" can't be a block label.", shown);
        return;
    }
    for (size_t i = 0; i + 1 < t->frame_count; i++) {
        if (t->frames[i].block && strcmp(t->frames[i].label, frame->label) == 0) {
            report(t, line_number,
                   "the label \"%s\" is already used by the block on line %lu.",
                   frame->written, (unsigned long)t->frames[i].line);
            return;
        }
    }
}

static size_t find_word(const char *line, const Token *tokens, size_t count, size_t from,
                        const char *word)
{
    for (size_t i = from; i < count; i++) {
        if (token_is(line, &tokens[i], word)) {
            return i;
        }
    }
    return count;
}

static void open_condition(BlockTracker *t, size_t line_number, const char *line,
                           const Token *tokens, size_t count, size_t at, bool is_if);

/* What follows `then`, `do` or `else`: `start`, or one statement. */
static void read_body(BlockTracker *t, size_t line_number, const char *line,
                      const Token *tokens, size_t count, size_t at, size_t event_index)
{
    BlockFrame *frame = top(t);
    if (frame == NULL || at >= count) {
        part_ended(t, line_number);
        return;
    }
    if (token_is(line, &tokens[at], "start")) {
        if (event_index < t->event_count) {
            t->events[event_index].starts = true;
        }
        read_start(t, frame, line_number, line, tokens, count, at);
        return;
    }
    KeywordMatch match;
    if (frame->kind == FRAME_ELSE && registry_match(line, tokens, count, at, &match) &&
        match.keyword == KW_IF) {
        frame->waits_child = true;
        open_condition(t, line_number, line, tokens, count, at, true);
        return;
    }
    event(t, BLOCK_STATEMENT, line_number, at, count, false);
    part_ended(t, line_number);
}

static void open_condition(BlockTracker *t, size_t line_number, const char *line,
                           const Token *tokens, size_t count, size_t at, bool is_if)
{
    size_t connector = find_word(line, tokens, count, at + 1, is_if ? "then" : "do");
    if (connector == count) {
        return; /* reported by the first-word rule */
    }
    size_t index = t->event_count;
    /* `for each` is two words; `if` and `while` are one. */
    bool each = !is_if && token_is(line, &tokens[at], "for");
    event(t, is_if ? BLOCK_IF : each ? BLOCK_FOR : BLOCK_WHILE, line_number, at + (each ? 2 : 1),
          connector, false);
    if (push(t, is_if ? FRAME_IF : each ? FRAME_FOR : FRAME_WHILE, line_number) != NULL) {
        read_body(t, line_number, line, tokens, count, connector + 1, index);
    }
}

static void read_end(BlockTracker *t, size_t line_number, const char *line,
                     const Token *tokens, size_t count)
{
    BlockFrame *frame = top(t);
    event(t, BLOCK_END_LINE, line_number, 0, count, false);
    if (frame == NULL || !frame->block) {
        report(t, line_number, "\"end\" has no \"start\" to close.");
        return;
    }
    char label[64] = "", written[64] = "";
    if (count > 1) {
        const Token *token = &tokens[1];
        size_t length = token->length < sizeof label - 1 ? token->length : sizeof label - 1;
        memcpy(written, line + token->start, length);
        for (size_t i = 0; i < length; i++) {
            char c = written[i];
            label[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        }
    }
    if (!frame->loose && (count > 2 || strcmp(label, frame->label) != 0)) {
        char end_words[80], start_words[80];
        snprintf(end_words, sizeof end_words, "end%s%s", written[0] ? " " : "", written);
        snprintf(start_words, sizeof start_words, "start%s%s", frame->written[0] ? " " : "",
                 frame->written);
        report(t, line_number, "\"%s\" doesn't match \"%s\" on line %lu.", end_words,
               start_words, (unsigned long)frame->line);
    }
    part_ended(t, line_number);
}

void blocks_line(BlockTracker *t, size_t line_number, const char *line, const Token *tokens,
                 size_t count)
{
    t->event_count = 0;
    KeywordMatch match;
    bool matched = registry_match(line, tokens, count, 0, &match);

    if (matched && match.keyword == KW_ELSE) {
        BlockFrame *frame = top(t);
        if (!t->pending_if || frame == NULL) {
            report(t, line_number, "\"else\" has no \"if\" before it.");
            return;
        }
        t->pending_if = false;
        frame->kind = FRAME_ELSE;
        size_t index = t->event_count;
        event(t, BLOCK_ELSE, line_number, 0, 0, false);
        read_body(t, line_number, line, tokens, count, 1, index);
        return;
    }
    resolve_pending(t);
    if (!matched) {
        event(t, BLOCK_STATEMENT, line_number, 0, count, false);
        return;
    }
    switch (match.keyword) {
    case KW_END:
        read_end(t, line_number, line, tokens, count);
        break;
    case KW_IF:
        open_condition(t, line_number, line, tokens, count, 0, true);
        break;
    case KW_WHILE:
    case KW_FOR_EACH:
        open_condition(t, line_number, line, tokens, count, 0, false);
        break;
    case KW_WITHOUT_BLOCKING: {
        /* `start`, with a label or none, or one statement. */
        size_t index = t->event_count;
        bool labeled = count == 4 && token_is(line, &tokens[2], "start");
        event(t, BLOCK_NONBLOCKING, line_number, labeled ? 3 : count, count, false);
        if (push(t, FRAME_NONBLOCKING, line_number) != NULL) {
            read_body(t, line_number, line, tokens, count, 2, index);
        }
        break;
    }
    case KW_ATTEMPT: {
        /* `start`, with a label or none, or one statement (3.22). */
        size_t index = t->event_count;
        bool labeled = count == 3 && token_is(line, &tokens[1], "start");
        event(t, BLOCK_ATTEMPT, line_number, labeled ? 2 : count, count, false);
        if (push(t, FRAME_ATTEMPT, line_number) != NULL) {
            read_body(t, line_number, line, tokens, count, 1, index);
        }
        break;
    }
    case KW_ON: {
        /* Not compiled yet, but a block one of these opens still needs its
         * `end` to be matched. */
        size_t start = count;
        if (count >= 2 && token_is(line, &tokens[count - 1], "start")) {
            start = count - 1;
        } else if (count >= 3 && token_is(line, &tokens[count - 2], "start")) {
            start = count - 2;
        }
        /* `on request start`, with a label or none, is the one built so far. */
        bool request = match.keyword == KW_ON && start == 2 && token_is(line, &tokens[1], "request");
        /* And `on route <path> start`. */
        bool route = match.keyword == KW_ON && start == 3 && token_is(line, &tokens[1], "route");
        /* And `on error start` (3.22). */
        bool error = match.keyword == KW_ON && start == 2 && token_is(line, &tokens[1], "error");
        event(t,
              request ? BLOCK_REQUEST
              : error ? BLOCK_ERROR
              : route ? BLOCK_ROUTE
              : start < count ? BLOCK_OTHER
                              : BLOCK_STATEMENT,
              line_number, route ? 2 : 0, route ? 3 : count, request || route || error);
        if (start < count) {
            BlockFrame *frame = push(t,
                                     request ? FRAME_REQUEST
                                     : error ? FRAME_ERROR
                                     : route ? FRAME_ROUTE
                                             : FRAME_OTHER,
                                     line_number);
            if (frame != NULL) {
                read_start(t, frame, line_number, line, tokens, count, start);
            }
        }
        break;
    }
    default:
        event(t, BLOCK_STATEMENT, line_number, 0, count, false);
        break;
    }
}

void blocks_finish(BlockTracker *t)
{
    t->event_count = 0;
    resolve_pending(t);
    while (t->frame_count > 0) {
        BlockFrame *frame = top(t);
        if (frame->block) {
            report(t, frame->line, "\"start\" has no \"end\".");
        }
        close_top(t, frame->last_line);
    }
}
