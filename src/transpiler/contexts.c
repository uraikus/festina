#include "contexts.h"

#include <stdlib.h>
#include <string.h>

#include "fnb.h"

#define NOWHERE SIZE_MAX

/* The key, among the blocks that may be running, for whether the request
 * being followed has had its response. It is no block's number. */
#define RESPONDED UINT32_MAX

/* A context is numbered 0 for the main program, and a block's index plus
 * one for a non-blocking block. A block always has a higher number than
 * the context that starts it. */

/* A stretch of the starting context's instructions, [from, to), through
 * which a block may be running. */
typedef struct {
    size_t from, to;
} Range;

struct ContextBlock {
    size_t start, end;    /* its NONBLOCKING and END instructions */
    uint32_t parent;      /* the context that starts it */
    uint32_t first_child; /* the blocks it starts itself, as contexts; 0 ends the list */
    uint32_t next_sibling;
    bool multi; /* a new run can start while an earlier one is still going */
    bool error;   /* the `on error` block: a run for each failure nothing catches */
    bool request; /* the `on request` block: a run for each request, from its
                     `end` until the program stops */
    size_t open_from; /* where the range still open began, or NOWHERE */
    Range *ranges;
    size_t range_count, range_capacity;
};

struct ContextFrame {
    uint32_t context;
    size_t held_start; /* where its locked slots begin in `held` */
    size_t held_depth; /* how many of its `if`s and loops were open when it locked */
    size_t held_index; /* the LOCK instruction */
    size_t open_base;  /* how many `if`s and loops were open when it began */
};

struct ContextUse {
    uint32_t slot;
    uint32_t owner; /* the context that assigned the slot */
    uint32_t context;
    size_t index;
    uint8_t use;     /* an FnbUse */
    uint8_t problem; /* 0, or a ContextProblem plus one */
    bool locked;
};

/* What one slot's users need, per context, while its uses are weighed. */
typedef struct {
    uint32_t stamp;     /* the slot being weighed when the rest was last reset */
    uint32_t linked;    /* likewise, when it joined its parent's list */
    uint32_t first_kid; /* the blocks it starts whose contexts use the slot */
    uint32_t next_kid;
    size_t low, high; /* its own uses of the slot, in the sorted array */
    uint8_t within;   /* USED and CHANGED: by it or by a block inside it */
    uint8_t need;     /* READS and WRITES: which of its uses need a lock */
    uint8_t total;    /* `need`, with every context around it */
} Scratch;

enum { USED = 1, CHANGED = 2 };
enum { READS = 1, WRITES = 2 };

static bool grow(Contexts *c, void *items, size_t count, size_t *capacity, size_t size)
{
    void **array = items;
    if (count < *capacity) {
        return true;
    }
    size_t wanted = *capacity ? *capacity * 2 : 16;
    void *bigger = realloc(*array, wanted * size);
    if (bigger == NULL) {
        c->out_of_memory = true;
        return false;
    }
    *array = bigger;
    *capacity = wanted;
    return true;
}

void contexts_init(Contexts *c, ContextReport report, void *report_context)
{
    memset(c, 0, sizeof *c);
    c->report = report;
    c->report_context = report_context;
    flow_init(&c->running);
    flow_init(&c->owners);
}

void contexts_free(Contexts *c)
{
    for (size_t i = 0; i < c->block_count; i++) {
        free(c->blocks[i].ranges);
    }
    free(c->blocks);
    free(c->frames);
    free(c->held);
    free(c->opened);
    free(c->loops);
    free(c->uses);
    free(c->pending);
    free(c->carried);
    flow_free(&c->running);
    flow_free(&c->owners);
    memset(c, 0, sizeof *c);
}

bool contexts_used(const Contexts *c)
{
    return c->used;
}

static void report(Contexts *c, ContextProblem problem, size_t index, uint32_t slot,
                   uint32_t other_slot, size_t other_index)
{
    if (c->report != NULL) {
        c->report(c->report_context, problem, index, slot, other_slot, other_index);
    }
}

/* The innermost open context; the main program is opened on first need. */
static ContextFrame *top(Contexts *c)
{
    if (c->frame_count == 0) {
        if (!grow(c, &c->frames, 0, &c->frame_capacity, sizeof *c->frames)) {
            return NULL;
        }
        memset(&c->frames[0], 0, sizeof c->frames[0]);
        c->frame_count = 1;
    }
    return &c->frames[c->frame_count - 1];
}

static void add_range(Contexts *c, ContextBlock *block, size_t from, size_t to)
{
    if (from < to &&
        grow(c, &block->ranges, block->range_count, &block->range_capacity, sizeof *block->ranges)) {
        block->ranges[block->range_count++] = (Range){from, to};
    }
}

/* Notes that a block may be running from here on, or no longer is. */
static void track(Contexts *c, uint32_t key, FlowStatus status)
{
    if (key == 0 || key > c->block_count) {
        return;
    }
    ContextBlock *block = &c->blocks[key - 1];
    if (status != FLOW_NONE && block->open_from == NOWHERE) {
        block->open_from = c->now;
    } else if (status == FLOW_NONE && block->open_from != NOWHERE) {
        add_range(c, block, block->open_from, c->now);
        block->open_from = NOWHERE;
    }
}

static void set_running(Contexts *c, uint32_t key, FlowStatus status)
{
    flow_set(&c->running, key, status, 0);
    track(c, key, status);
}

static void running_changed(void *context, uint32_t key, FlowState state)
{
    track(context, key, state.status);
}

/* A loop's body left a block in another state than it found it. */
static void running_problem(void *context, FlowProblem problem, uint32_t key, uint32_t before,
                            uint32_t after)
{
    Contexts *c = context;
    if (problem == FLOW_CONFLICT) {
        return;
    }
    if (key == RESPONDED) {
        /* A response inside a loop could be sent twice, or not at all. */
        if (after != FLOW_NONE) {
            report(c, CONTEXT_RESPOND_IN_LOOP, c->now, 0, 0, 0);
        }
        return;
    }
    (void)before;
    if (grow(c, &c->pending, c->pending_count + 1, &c->pending_capacity, sizeof *c->pending)) {
        c->pending[c->pending_count++] = key;
        c->pending[c->pending_count++] = after;
    }
}

/* Where an `if` part, a loop body or a block ends: a lock taken in it must
 * have been given back. */
static void close_part(Contexts *c, ContextFrame *frame)
{
    if (c->held_count > frame->held_start &&
        frame->held_depth == c->open_count - frame->open_base) {
        report(c, CONTEXT_LOCK_LEFT, c->now, c->held[frame->held_start], 0, 0);
        c->held_count = frame->held_start;
    }
}

static void open_control(Contexts *c, bool loop)
{
    size_t capacity = c->open_capacity;
    if (!grow(c, &c->opened, c->open_count, &capacity, sizeof *c->opened) ||
        !grow(c, &c->loops, c->open_count, &c->open_capacity, sizeof *c->loops)) {
        return;
    }
    c->opened[c->open_count] = c->now;
    c->loops[c->open_count++] = loop;
    if (loop) {
        flow_while(&c->running);
    } else {
        flow_if(&c->running);
    }
}

static void close_control(Contexts *c)
{
    size_t start = c->opened[--c->open_count];
    FlowHandler handler = {c, running_problem, running_changed};
    c->pending_count = 0;
    flow_end(&c->running, &handler);
    for (size_t i = 0; i + 1 < c->pending_count; i += 2) {
        uint32_t key = c->pending[i];
        if (key == 0 || key > c->block_count) {
            continue;
        }
        ContextBlock *block = &c->blocks[key - 1];
        if (c->pending[i + 1] != FLOW_NONE) {
            /* Still going where the body ends, so it is going where the
             * body begins again; and when the body also starts it, two
             * runs can be going at once. */
            add_range(c, block, start, c->now);
            if (block->start > start) {
                block->multi = true;
            }
        }
        /* The body may not have run at all. */
        set_running(c, key, FLOW_MAYBE);
    }
    /* What may have been running where a `stop loop` left this loop may
     * be running after it. */
    size_t kept = 0;
    for (size_t i = 0; i + 1 < c->carried_count; i += 2) {
        if (c->carried[i] == start) {
            set_running(c, (uint32_t)c->carried[i + 1], FLOW_MAYBE);
        } else {
            c->carried[kept++] = c->carried[i];
            c->carried[kept++] = c->carried[i + 1];
        }
    }
    c->carried_count = kept;
}

/* `stop loop`: the loop whose opening instruction is `start` ends here. */
static void stop_loop(Contexts *c, ContextFrame *frame, uint64_t start)
{
    size_t at = c->open_count;
    while (at > frame->open_base && !(c->loops[at - 1] && c->opened[at - 1] == start)) {
        at--;
    }
    if (at == frame->open_base) {
        return; /* no such loop: the caller reports that */
    }
    /* A lock taken inside the loop would never be given back. */
    if (c->held_count > frame->held_start && frame->held_depth > at - 1 - frame->open_base) {
        report(c, CONTEXT_LOCK_LEFT, c->now, c->held[frame->held_start], 0, 0);
        c->held_count = frame->held_start;
    }
    for (size_t i = 0; i < c->block_count; i++) {
        if (c->blocks[i].parent == frame->context &&
            flow_get(&c->running, (uint32_t)i + 1).status != FLOW_NONE &&
            grow(c, &c->carried, c->carried_count + 1, &c->carried_capacity,
                 sizeof *c->carried)) {
            c->carried[c->carried_count++] = (size_t)start;
            c->carried[c->carried_count++] = i + 1;
        }
    }
}

static void open_block(Contexts *c, ContextFrame *frame)
{
    if (c->block_count >= UINT32_MAX - 1 ||
        !grow(c, &c->blocks, c->block_count, &c->block_capacity, sizeof *c->blocks) ||
        !grow(c, &c->frames, c->frame_count, &c->frame_capacity, sizeof *c->frames)) {
        return;
    }
    frame = &c->frames[c->frame_count - 1]; /* the array may have moved */
    uint32_t context = (uint32_t)c->block_count + 1;
    ContextBlock *block = &c->blocks[c->block_count++];
    memset(block, 0, sizeof *block);
    block->start = c->now;
    block->end = NOWHERE;
    block->open_from = NOWHERE;
    block->parent = frame->context;
    if (frame->context != 0) {
        block->next_sibling = c->blocks[frame->context - 1].first_child;
        c->blocks[frame->context - 1].first_child = context;
    }
    ContextFrame *inner = &c->frames[c->frame_count++];
    memset(inner, 0, sizeof *inner);
    inner->context = context;
    inner->held_start = c->held_count;
    inner->open_base = c->open_count;
}

static void close_block(Contexts *c, ContextFrame *frame)
{
    uint32_t context = frame->context;
    ContextBlock *block = &c->blocks[context - 1];
    close_part(c, frame);
    c->held_count = frame->held_start;
    if (block->request) {
        /* Every path through it has sent its one response; `other_index`
         * says whether it is a route. */
        if (flow_get(&c->running, RESPONDED).status != FLOW_LIVE) {
            report(c, CONTEXT_RESPOND_MISSING, c->now, 0, 0, c->in_route ? 1 : 0);
        }
        flow_set(&c->running, RESPONDED, FLOW_NONE, 0);
        c->request_frame = 0;
        c->in_route = false;
    }
    if (block->error) {
        c->error_frame = 0;
    }
    /* A context waits for the blocks it started before it ends. */
    for (uint32_t child = block->first_child; child != 0;
         child = c->blocks[child - 1].next_sibling) {
        set_running(c, child, FLOW_NONE);
    }
    block->end = c->now;
    c->frame_count--;
    set_running(c, context, FLOW_LIVE);
}

/* The block whose NONBLOCKING instruction is `start`, as a context; 0 for none. */
static uint32_t block_at(const Contexts *c, uint64_t start)
{
    size_t low = 0, high = c->block_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (c->blocks[middle].start < start) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < c->block_count && c->blocks[low].start == start ? (uint32_t)low + 1 : 0;
}

static void wait(Contexts *c, ContextFrame *frame, uint64_t start)
{
    uint32_t context = block_at(c, start);
    if (context == 0) {
        report(c, CONTEXT_WAIT_UNKNOWN, c->now, 0, 0, 0);
        return;
    }
    const ContextBlock *block = &c->blocks[context - 1];
    if (block->parent != frame->context || block->end == NOWHERE || block->request) {
        report(c, CONTEXT_WAIT_OTHER, c->now, 0, 0, block->start);
        return;
    }
    if (c->held_count > frame->held_start) {
        report(c, CONTEXT_WAIT_LOCKED, c->now, c->held[frame->held_start], 0, 0);
    }
    set_running(c, context, FLOW_NONE);
}

static int compare_slots(const void *a, const void *b)
{
    uint32_t left = *(const uint32_t *)a, right = *(const uint32_t *)b;
    return left < right ? -1 : left > right;
}

static void lock(Contexts *c, ContextFrame *frame, const uint64_t *operands, size_t count)
{
    if (count == 0) {
        return;
    }
    if (c->held_count > frame->held_start) {
        report(c, CONTEXT_LOCK_HELD, c->now, c->held[frame->held_start], (uint32_t)operands[0],
               0);
        return;
    }
    uint32_t *sorted = malloc(count * sizeof *sorted);
    if (sorted == NULL) {
        c->out_of_memory = true;
        return;
    }
    for (size_t i = 0; i < count; i++) {
        sorted[i] = (uint32_t)operands[i];
    }
    qsort(sorted, count, sizeof *sorted, compare_slots);
    for (size_t i = 1; i < count; i++) {
        if (sorted[i] == sorted[i - 1]) {
            report(c, CONTEXT_LOCK_TWICE, c->now, sorted[i], 0, 0);
            free(sorted);
            return;
        }
    }
    free(sorted);
    for (size_t i = 0; i < count; i++) {
        if (grow(c, &c->held, c->held_count, &c->held_capacity, sizeof *c->held)) {
            c->held[c->held_count++] = (uint32_t)operands[i];
        }
    }
    frame->held_depth = c->open_count - frame->open_base;
    frame->held_index = c->now;
}

static void unlock(Contexts *c, ContextFrame *frame, const uint64_t *operands, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        uint32_t slot = (uint32_t)operands[i];
        size_t at = frame->held_start;
        while (at < c->held_count && c->held[at] != slot) {
            at++;
        }
        if (at == c->held_count) {
            report(c, CONTEXT_UNLOCK_NOT_HELD, c->now, slot, 0, 0);
        } else if (frame->held_depth != c->open_count - frame->open_base) {
            report(c, CONTEXT_UNLOCK_OUTSIDE, c->now, slot, 0, 0);
        } else {
            memmove(&c->held[at], &c->held[at + 1], (c->held_count - at - 1) * sizeof *c->held);
            c->held_count--;
        }
    }
}

/* `on request`: a block that runs once for each request, from the line it
 * ends on until the program stops (3.16). */
static void open_request(Contexts *c, ContextFrame *frame)
{
    if (c->has_request) {
        report(c, CONTEXT_REQUEST_TWICE, c->now, 0, 0, c->request_at);
    } else if (frame->context != 0 || c->open_count > frame->open_base) {
        report(c, CONTEXT_REQUEST_INSIDE, c->now, 0, 0, 0);
    }
    size_t before = c->block_count;
    open_block(c, frame);
    if (c->block_count > before) {
        c->blocks[before].request = true;
        c->blocks[before].multi = true;
        if (c->request_frame == 0) {
            c->request_frame = c->frame_count;
        }
    }
    if (!c->has_request) {
        c->has_request = true;
        c->request_at = c->now;
    }
}

/* `on error`: a block that runs once for each failure no attempt catches,
 * from the line it ends on until the program stops, and so many at once
 * (3.22). */
static void open_error(Contexts *c, ContextFrame *frame)
{
    if (c->has_error) {
        report(c, CONTEXT_ERROR_TWICE, c->now, 0, 0, c->error_at);
    } else if (frame->context != 0 || c->open_count > frame->open_base) {
        report(c, CONTEXT_ERROR_INSIDE, c->now, 0, 0, 0);
    }
    size_t before = c->block_count;
    open_block(c, frame);
    if (c->block_count > before) {
        c->blocks[before].error = true;
        c->blocks[before].multi = true;
        if (c->error_frame == 0) {
            c->error_frame = c->frame_count;
        }
    }
    if (!c->has_error) {
        c->has_error = true;
        c->error_at = c->now;
    }
}

/* `on route`: a block that answers the requests `use route` hands it, so
 * it runs as they do: many at once, until the program stops. */
static void open_route(Contexts *c, ContextFrame *frame)
{
    if (frame->context != 0 || c->open_count > frame->open_base) {
        report(c, CONTEXT_ROUTE_INSIDE, c->now, 0, 0, 0);
    }
    if (!c->has_route) {
        c->has_route = true;
        c->route_at = c->now;
    }
    size_t before = c->block_count;
    open_block(c, frame);
    if (c->block_count > before) {
        c->blocks[before].request = true;
        c->blocks[before].multi = true;
        if (c->request_frame == 0) {
            c->request_frame = c->frame_count;
            c->in_route = true;
        }
    }
}

/* A response, or the http code or a header set before it. */
static void answer(Contexts *c, bool responds)
{
    if (c->request_frame == 0) {
        report(c, responds ? CONTEXT_RESPOND_OUTSIDE : CONTEXT_SET_OUTSIDE, c->now, 0, 0, 0);
        return;
    }
    if (c->frame_count != c->request_frame) {
        report(c, responds ? CONTEXT_RESPOND_IN_BLOCK : CONTEXT_SET_IN_BLOCK, c->now, 0, 0, 0);
        return;
    }
    FlowStatus sent = flow_get(&c->running, RESPONDED).status;
    if (!responds) {
        if (sent != FLOW_NONE) {
            report(c, CONTEXT_SET_AFTER_RESPONSE, c->now, 0, 0, 0);
        }
        return;
    }
    if (sent != FLOW_NONE) {
        report(c, sent == FLOW_LIVE ? CONTEXT_RESPOND_TWICE : CONTEXT_RESPOND_MAYBE_TWICE, c->now,
               0, 0, 0);
    }
    flow_set(&c->running, RESPONDED, FLOW_LIVE, 0);
}

static void note_use(void *context, uint32_t slot, FnbUse use)
{
    Contexts *c = context;
    ContextFrame *frame = top(c);
    if (frame == NULL) {
        return;
    }
    if (use == FNB_USE_ASSIGN) {
        flow_set(&c->owners, slot, FLOW_LIVE, frame->context);
    }
    /* Nothing can meet a use made before any block exists and outside
     * every loop, so those aren't kept. */
    FlowState owner = flow_get(&c->owners, slot);
    if (owner.status != FLOW_LIVE || (c->block_count == 0 && c->open_count == 0) ||
        !grow(c, &c->uses, c->use_count, &c->use_capacity, sizeof *c->uses)) {
        return;
    }
    ContextUse *made = &c->uses[c->use_count++];
    made->slot = slot;
    made->owner = owner.tag;
    made->context = frame->context;
    made->index = c->now;
    made->use = (uint8_t)use;
    made->problem = 0;
    made->locked = false;
    for (size_t i = frame->held_start; i < c->held_count; i++) {
        made->locked = made->locked || c->held[i] == slot;
    }
}

void contexts_instruction(Contexts *c, size_t index, uint16_t opcode, uint16_t flags,
                          const uint64_t *operands, size_t count)
{
    ContextFrame *frame = top(c);
    if (frame == NULL) {
        return;
    }
    c->now = index;
    size_t depth = c->open_count - frame->open_base;
    if (c->request_frame == 0 && fnb_reads_request(opcode, flags, operands, count)) {
        report(c, CONTEXT_THE_OUTSIDE, index, 0, 0, 0);
    }
    if (c->frame_count != c->error_frame && fnb_reads_error(opcode, flags, operands, count)) {
        /* The failure belongs to the run of `on error` it was started for. */
        report(c, CONTEXT_ERROR_OUTSIDE, index, 0, 0, 0);
    }
    switch (opcode) {
    case OP_OPEN_PORT:
    case OP_OPEN_PORT_SECURE:
        if (!c->has_port) {
            c->has_port = true;
            c->port_at = index;
        }
        fnb_slot_uses(opcode, flags, operands, count, note_use, c);
        break;
    case OP_ON_REQUEST:
        c->used = true;
        open_request(c, frame);
        break;
    case OP_ON_ERROR:
        c->used = true;
        open_error(c, frame);
        break;
    case OP_ON_ROUTE:
        c->used = true;
        open_route(c, frame);
        break;
    case OP_USE_ROUTE:
        if (!c->has_use) {
            c->has_use = true;
            c->use_at = index;
        }
        /* The route responds, so this is the request's response (3.16). */
        if (c->request_frame == 0 || c->in_route || c->frame_count != c->request_frame) {
            report(c, CONTEXT_USE_ROUTE_OUTSIDE, index, 0, 0, 0);
        } else {
            answer(c, true);
        }
        break;
    case OP_SET_STATUS:
    case OP_SET_HEADER:
        answer(c, false);
        fnb_slot_uses(opcode, flags, operands, count, note_use, c);
        break;
    case OP_RESPOND_TEXT:
    case OP_RESPOND_TEXT_CONSTANT:
    case OP_RESPOND_TEXT_PARTS:
    case OP_RESPOND_INTEGER:
    case OP_RESPOND_DECIMAL:
    case OP_RESPOND_BOOLEAN:
    case OP_RESPOND_THING:
    case OP_RESPOND_GROUP:
    case OP_RESPOND_FILE:
    case OP_RESPOND_STATUS:
        answer(c, true);
        fnb_slot_uses(opcode, flags, operands, count, note_use, c);
        break;
    case OP_STOP_LOOP:
        if (count > 0) {
            stop_loop(c, frame, operands[0]);
        }
        break;
    case OP_IF:
    case OP_WHILE:
    case OP_FOR_EACH:
        /* A loop's test is read again each time round, so it belongs to
         * the loop. */
        open_control(c, opcode != OP_IF);
        fnb_slot_uses(opcode, flags, operands, count, note_use, c);
        break;
    case OP_ATTEMPT:
        /* An attempt's statements run or not, as an `if` part's do. */
        open_control(c, false);
        break;
    case OP_ELSE:
        if (depth > 0 && !c->loops[c->open_count - 1]) {
            FlowHandler handler = {c, running_problem, running_changed};
            close_part(c, frame);
            flow_else(&c->running, &handler);
        }
        break;
    case OP_END:
        if (depth > 0) {
            close_part(c, frame);
            close_control(c);
        } else if (frame->context != 0) {
            close_block(c, frame);
        }
        break;
    case OP_NONBLOCKING:
        c->used = true;
        open_block(c, frame);
        break;
    case OP_WAIT:
        c->used = true;
        if (count > 0) {
            wait(c, frame, operands[0]);
        }
        break;
    case OP_LOCK:
        c->used = true;
        lock(c, frame, operands, count);
        break;
    case OP_UNLOCK:
        c->used = true;
        unlock(c, frame, operands, count);
        break;
    default:
        fnb_slot_uses(opcode, flags, operands, count, note_use, c);
        break;
    }
    if (c->running.out_of_memory || c->owners.out_of_memory) {
        c->out_of_memory = true;
    }
}

/* ---- Which uses need a lock ---- */

static int compare_ranges(const void *a, const void *b)
{
    const Range *left = a, *right = b;
    return left->from < right->from ? -1 : left->from > right->from;
}

/* Sorts a block's ranges and joins those that touch. */
static void settle_ranges(ContextBlock *block)
{
    if (block->range_count == 0) {
        return;
    }
    qsort(block->ranges, block->range_count, sizeof *block->ranges, compare_ranges);
    size_t kept = 0;
    for (size_t i = 1; i < block->range_count; i++) {
        if (block->ranges[i].from <= block->ranges[kept].to) {
            if (block->ranges[i].to > block->ranges[kept].to) {
                block->ranges[kept].to = block->ranges[i].to;
            }
        } else {
            block->ranges[++kept] = block->ranges[i];
        }
    }
    block->range_count = kept + 1;
}

/* Whether the block may be running when its starter reaches `index`. */
static bool running_at(const ContextBlock *block, size_t index)
{
    size_t low = 0, high = block->range_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (block->ranges[middle].to <= index) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < block->range_count && block->ranges[low].from <= index;
}

/* By slot, then by the context that assigned it, then by user, in order. */
static int compare_by_slot(const void *a, const void *b)
{
    const ContextUse *left = a, *right = b;
    if (left->slot != right->slot) {
        return left->slot < right->slot ? -1 : 1;
    }
    if (left->owner != right->owner) {
        return left->owner < right->owner ? -1 : 1;
    }
    if (left->context != right->context) {
        return left->context < right->context ? -1 : 1;
    }
    return left->index < right->index ? -1 : left->index > right->index;
}

static int compare_by_index(const void *a, const void *b)
{
    const ContextUse *left = a, *right = b;
    if (left->index != right->index) {
        return left->index < right->index ? -1 : 1;
    }
    if (left->slot != right->slot) {
        return left->slot < right->slot ? -1 : 1;
    }
    return left->problem < right->problem ? -1 : left->problem > right->problem;
}

static int compare_contexts(const void *a, const void *b)
{
    uint32_t left = *(const uint32_t *)a, right = *(const uint32_t *)b;
    return left < right ? -1 : left > right;
}

static void prepare(Scratch *scratch, uint32_t context, uint32_t stamp)
{
    Scratch *s = &scratch[context];
    if (s->stamp != stamp) {
        s->stamp = stamp;
        s->first_kid = 0;
        s->low = s->high = 0;
        s->within = s->need = s->total = 0;
    }
}

/* Weighs uses[from..to), every use of one slot while one context owned it.
 * Two uses can meet when their contexts can be going at the same time, and
 * a use needs a lock when it can meet one that changes the slot, or changes
 * the slot itself and can meet any. */
static void weigh(Contexts *c, Scratch *scratch, uint32_t *touched, size_t from, size_t to,
                  uint32_t stamp)
{
    uint32_t owner = c->uses[from].owner;
    size_t touched_count = 0;
    prepare(scratch, owner, stamp);

    /* What each context between the owner and a user holds within it. */
    for (size_t i = from; i < to; i++) {
        const ContextUse *use = &c->uses[i];
        uint8_t bits = USED | (use->use != FNB_USE_READ ? CHANGED : 0);
        prepare(scratch, use->context, stamp);
        if (scratch[use->context].high == 0) {
            scratch[use->context].low = i;
        }
        scratch[use->context].high = i + 1;
        for (uint32_t x = use->context; x != owner && x != 0;) {
            uint32_t parent = c->blocks[x - 1].parent;
            prepare(scratch, x, stamp);
            prepare(scratch, parent, stamp);
            if (scratch[x].linked != stamp) {
                scratch[x].linked = stamp;
                scratch[x].next_kid = scratch[parent].first_kid;
                scratch[parent].first_kid = x;
                touched[touched_count++] = x;
            }
            if ((scratch[x].within & bits) == bits) {
                break; /* and so has every context around it */
            }
            scratch[x].within |= bits;
            x = parent;
        }
    }
    if (touched_count == 0) {
        return; /* only its owner uses it */
    }
    qsort(touched, touched_count, sizeof *touched, compare_contexts);

    for (size_t t = 0; t < touched_count; t++) {
        uint32_t x = touched[t];
        const ContextBlock *block = &c->blocks[x - 1];
        Scratch *s = &scratch[x];
        /* The context that starts it uses the slot while it may be going. */
        const Scratch *starter = &scratch[block->parent];
        uint8_t met = 0;
        for (size_t i = starter->low; i < starter->high; i++) {
            /* Assigning and freeing are the owner's alone, and have a rule
             * of their own. */
            if (c->uses[i].use != FNB_USE_ASSIGN && c->uses[i].use != FNB_USE_RELEASE &&
                running_at(block, c->uses[i].index)) {
                met |= USED | (c->uses[i].use != FNB_USE_READ ? CHANGED : 0);
            }
        }
        if (met & CHANGED) {
            s->need |= READS;
        }
        if (met & USED) {
            s->need |= WRITES;
        }
        /* Another run of itself. */
        if (block->multi) {
            s->need |= WRITES | ((s->within & CHANGED) ? READS : 0);
        }
        /* A block the same context starts, while either may be going. */
        for (uint32_t y = s->next_kid; y != 0; y = scratch[y].next_kid) {
            const ContextBlock *other = &c->blocks[y - 1];
            if (running_at(block, other->start) || running_at(other, block->start)) {
                s->need |= WRITES | ((scratch[y].within & CHANGED) ? READS : 0);
                scratch[y].need |= WRITES | ((s->within & CHANGED) ? READS : 0);
            }
        }
    }
    /* A context's uses also meet what the contexts around it meet. Those
     * have lower numbers, so they are done first. */
    for (size_t t = 0; t < touched_count; t++) {
        uint32_t x = touched[t];
        uint32_t parent = c->blocks[x - 1].parent;
        scratch[x].total = scratch[x].need | (parent == owner ? 0 : scratch[parent].total);
    }

    for (size_t i = from; i < to; i++) {
        ContextUse *use = &c->uses[i];
        bool reads = use->use == FNB_USE_READ;
        uint8_t total = use->context == owner ? 0 : scratch[use->context].total;
        bool needs = (total & (reads ? READS : WRITES)) != 0;
        bool freed = false;
        /* The blocks this context starts that may be going right now. */
        for (uint32_t y = scratch[use->context].first_kid; y != 0; y = scratch[y].next_kid) {
            if (!running_at(&c->blocks[y - 1], use->index)) {
                continue;
            }
            needs = needs || (scratch[y].within & (reads ? CHANGED : USED)) != 0;
            freed = freed || use->use == FNB_USE_RELEASE;
        }
        if (freed) {
            use->problem = CONTEXT_FREED_IN_USE + 1;
        } else if (needs && !use->locked && use->use != FNB_USE_ASSIGN &&
                   use->use != FNB_USE_RELEASE) {
            use->problem = CONTEXT_NEEDS_LOCK + 1;
        }
    }
}

void contexts_finish(Contexts *c, size_t count)
{
    c->now = count;
    if (c->block_count > 0 && c->use_count > 0 && !c->out_of_memory) {
        for (size_t i = 0; i < c->block_count; i++) {
            ContextBlock *block = &c->blocks[i];
            if (block->open_from != NOWHERE) {
                add_range(c, block, block->open_from, count);
                block->open_from = NOWHERE;
            }
            settle_ranges(block);
        }
        Scratch *scratch = calloc(c->block_count + 1, sizeof *scratch);
        uint32_t *touched = malloc((c->block_count + 1) * sizeof *touched);
        if (scratch == NULL || touched == NULL) {
            c->out_of_memory = true;
        } else {
            qsort(c->uses, c->use_count, sizeof *c->uses, compare_by_slot);
            uint32_t stamp = 0;
            for (size_t from = 0, to; from < c->use_count; from = to) {
                to = from + 1;
                while (to < c->use_count && c->uses[to].slot == c->uses[from].slot &&
                       c->uses[to].owner == c->uses[from].owner) {
                    to++;
                }
                weigh(c, scratch, touched, from, to, ++stamp);
            }
            qsort(c->uses, c->use_count, sizeof *c->uses, compare_by_index);
            for (size_t i = 0; i < c->use_count; i++) {
                const ContextUse *use = &c->uses[i];
                /* An instruction that uses a slot twice is told once. */
                if (use->problem != 0 &&
                    (i == 0 || c->uses[i - 1].index != use->index ||
                     c->uses[i - 1].slot != use->slot ||
                     c->uses[i - 1].problem != use->problem)) {
                    report(c, (ContextProblem)(use->problem - 1), use->index, use->slot, 0, 0);
                }
            }
        }
        free(scratch);
        free(touched);
    }
    if (c->has_use && !c->has_route) {
        report(c, CONTEXT_USE_WITHOUT_ROUTES, c->use_at, 0, 0, 0);
    }
    if (c->has_route && !c->has_use) {
        report(c, CONTEXT_ROUTES_UNUSED, c->route_at, 0, 0, 0);
    }
    if (c->has_port && !c->has_request) {
        report(c, CONTEXT_PORT_UNANSWERED, c->port_at, 0, 0, 0);
    }
    if (c->frame_count > 0 && c->held_count > c->frames[0].held_start) {
        report(c, CONTEXT_LOCK_NEVER, c->frames[0].held_index, c->held[c->frames[0].held_start],
               0, 0);
    }
}
