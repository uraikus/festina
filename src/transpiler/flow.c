#include "flow.h"

#include <stdlib.h>
#include <string.h>

struct FlowEntry {
    uint32_t slot; /* 0 marks an empty entry */
    FlowState state;
    /* Scratch for a closing block: valid while `stamp` is the flow's. */
    uint32_t stamp;
    FlowState before; /* the state when the block opened */
    FlowState other;  /* the state the other path left */
};

struct FlowChange {
    uint32_t slot;
    FlowState state;
};

struct FlowFrame {
    bool loop;
    bool block;     /* a non-blocking block, which is also `loop` */
    uint32_t outer; /* block: the non-blocking block around it */
    bool has_else;
    bool attempt;
    size_t log_mark;   /* the log's length when this part opened */
    size_t saved_mark; /* the saved states' length when the block opened */
};

void flow_init(Flow *flow)
{
    memset(flow, 0, sizeof *flow);
}

void flow_free(Flow *flow)
{
    free(flow->entries);
    free(flow->log);
    free(flow->saved);
    free(flow->frames);
    free(flow->touched);
    flow_init(flow);
}

static bool same(FlowState a, FlowState b)
{
    return a.status == b.status && (a.status != FLOW_LIVE || a.tag == b.tag);
}

static bool grow(Flow *flow, void **items, size_t count, size_t *capacity, size_t size)
{
    if (count < *capacity) {
        return true;
    }
    size_t wanted = *capacity ? *capacity * 2 : 16;
    void *bigger = realloc(*items, wanted * size);
    if (bigger == NULL) {
        flow->out_of_memory = true;
        return false;
    }
    *items = bigger;
    *capacity = wanted;
    return true;
}

static FlowEntry *find(const Flow *flow, uint32_t slot)
{
    if (flow->capacity == 0) {
        return NULL;
    }
    size_t at = ((size_t)slot * 2654435761u) & (flow->capacity - 1);
    while (flow->entries[at].slot != 0) {
        if (flow->entries[at].slot == slot) {
            return &flow->entries[at];
        }
        at = (at + 1) & (flow->capacity - 1);
    }
    return NULL;
}

/* The slot's entry, added when it has none. NULL when out of memory. */
static FlowEntry *entry_of(Flow *flow, uint32_t slot)
{
    FlowEntry *entry = find(flow, slot);
    if (entry != NULL) {
        return entry;
    }
    if ((flow->used + 1) * 2 > flow->capacity) {
        size_t capacity = flow->capacity ? flow->capacity * 2 : 32;
        FlowEntry *entries = calloc(capacity, sizeof *entries);
        if (entries == NULL) {
            flow->out_of_memory = true;
            return NULL;
        }
        for (size_t i = 0; i < flow->capacity; i++) {
            if (flow->entries[i].slot != 0) {
                size_t at = ((size_t)flow->entries[i].slot * 2654435761u) & (capacity - 1);
                while (entries[at].slot != 0) {
                    at = (at + 1) & (capacity - 1);
                }
                entries[at] = flow->entries[i];
            }
        }
        free(flow->entries);
        flow->entries = entries;
        flow->capacity = capacity;
    }
    size_t at = ((size_t)slot * 2654435761u) & (flow->capacity - 1);
    while (flow->entries[at].slot != 0) {
        at = (at + 1) & (flow->capacity - 1);
    }
    flow->used++;
    entry = &flow->entries[at];
    memset(entry, 0, sizeof *entry);
    entry->slot = slot;
    return entry;
}

FlowState flow_get(const Flow *flow, uint32_t slot)
{
    const FlowEntry *entry = find(flow, slot);
    FlowState none = {FLOW_NONE, 0, 0};
    return entry != NULL ? entry->state : none;
}

static void record(Flow *flow, FlowChange **items, size_t *count, size_t *capacity,
                   uint32_t slot, FlowState state)
{
    if (grow(flow, (void **)items, *count, capacity, sizeof **items)) {
        (*items)[*count].slot = slot;
        (*items)[*count].state = state;
        (*count)++;
    }
}

void flow_set(Flow *flow, uint32_t slot, FlowStatus status, uint32_t tag)
{
    FlowEntry *entry = entry_of(flow, slot);
    FlowState state = {status, status == FLOW_LIVE ? tag : 0, 0};
    if (entry == NULL || same(entry->state, state)) {
        return;
    }
    /* A slot belongs to the block that assigned it until it is freed. */
    if (status != FLOW_NONE) {
        state.owner = entry->state.status != FLOW_NONE ? entry->state.owner : flow->block;
    }
    if (flow->frame_count > 0) {
        record(flow, &flow->log, &flow->log_count, &flow->log_capacity, slot, entry->state);
    }
    entry->state = state;
}

size_t flow_depth(const Flow *flow)
{
    return flow->frame_count;
}

bool flow_in_if_without_else(const Flow *flow)
{
    return flow->frame_count > 0 && !flow->frames[flow->frame_count - 1].loop &&
           !flow->frames[flow->frame_count - 1].has_else;
}

static void open(Flow *flow, bool loop)
{
    if (grow(flow, (void **)&flow->frames, flow->frame_count, &flow->frame_capacity,
             sizeof *flow->frames)) {
        FlowFrame *frame = &flow->frames[flow->frame_count++];
        frame->loop = loop;
        frame->block = false;
        frame->outer = 0;
        frame->has_else = false;
        frame->attempt = false;
        frame->log_mark = flow->log_count;
        frame->saved_mark = flow->saved_count;
    }
}

void flow_if(Flow *flow)
{
    open(flow, false);
}

void flow_while(Flow *flow)
{
    open(flow, true);
}

void flow_attempt(Flow *flow)
{
    size_t depth = flow->frame_count;
    open(flow, false);
    if (flow->frame_count > depth) {
        flow->frames[depth].attempt = true;
    }
}

void flow_block(Flow *flow)
{
    size_t depth = flow->frame_count;
    open(flow, true);
    if (flow->frame_count > depth) {
        flow->frames[depth].block = true;
        flow->frames[depth].outer = flow->block;
        flow->block = ++flow->blocks;
    }
}

bool flow_owned(const Flow *flow, uint32_t slot)
{
    FlowState state = flow_get(flow, slot);
    return state.status == FLOW_NONE || state.owner == flow->block;
}

static void touch(Flow *flow, FlowEntry *entry)
{
    entry->stamp = flow->stamp;
    if (grow(flow, (void **)&flow->touched, flow->touched_count, &flow->touched_capacity,
             sizeof *flow->touched)) {
        flow->touched[flow->touched_count++] = entry->slot;
    }
}

/* Gathers the slots changed since `mark`, each with the state it had then,
 * and takes those changes out of the log. */
static void gather(Flow *flow, size_t mark)
{
    flow->stamp++;
    flow->touched_count = 0;
    for (size_t i = flow->log_count; i > mark; i--) {
        FlowEntry *entry = find(flow, flow->log[i - 1].slot);
        if (entry == NULL) {
            continue;
        }
        if (entry->stamp != flow->stamp) {
            touch(flow, entry);
        }
        /* Walking backwards, the last one seen is the oldest. */
        entry->before = flow->log[i - 1].state;
        entry->other = entry->before;
    }
    flow->log_count = mark;
}

void flow_else(Flow *flow, const FlowHandler *handler)
{
    if (!flow_in_if_without_else(flow)) {
        return;
    }
    FlowFrame *frame = &flow->frames[flow->frame_count - 1];
    frame->has_else = true;
    gather(flow, frame->log_mark);
    /* Keep what the `then` part left, and go back to the state before it. */
    for (size_t i = 0; i < flow->touched_count; i++) {
        FlowEntry *entry = find(flow, flow->touched[i]);
        if (entry == NULL || same(entry->state, entry->before)) {
            continue;
        }
        record(flow, &flow->saved, &flow->saved_count, &flow->saved_capacity, entry->slot,
               entry->state);
        entry->state = entry->before;
        if (handler != NULL && handler->changed != NULL) {
            handler->changed(handler->context, entry->slot, entry->state);
        }
    }
}

static FlowState merge(const FlowHandler *handler, uint32_t slot, FlowState first,
                       FlowState second)
{
    FlowState maybe = {FLOW_MAYBE, 0, first.status != FLOW_NONE ? first.owner : second.owner};
    if (first.status == FLOW_NONE && second.status == FLOW_NONE) {
        return second;
    }
    if (first.status == FLOW_LIVE && second.status == FLOW_LIVE) {
        if (first.tag != second.tag && handler != NULL && handler->problem != NULL) {
            handler->problem(handler->context, FLOW_CONFLICT, slot, first.tag, second.tag);
        }
        return second;
    }
    return maybe;
}

/* Sets the state a closed block leaves, noting it as one change of the
 * block around it. */
static void settle(Flow *flow, const FlowHandler *handler, FlowEntry *entry, FlowState state)
{
    if (flow->frame_count > 0 && !same(state, entry->before)) {
        record(flow, &flow->log, &flow->log_count, &flow->log_capacity, entry->slot,
               entry->before);
    }
    if (!same(state, entry->state)) {
        entry->state = state;
        if (handler != NULL && handler->changed != NULL) {
            handler->changed(handler->context, entry->slot, state);
        }
    }
}

void flow_end(Flow *flow, const FlowHandler *handler)
{
    if (flow->frame_count == 0) {
        return;
    }
    FlowFrame frame = flow->frames[--flow->frame_count];
    gather(flow, frame.log_mark);

    if (frame.block) {
        flow->block = frame.outer;
    }
    if (frame.loop) {
        /* The body may run any number of times, or at any time, so it must
         * leave every slot as it found it. */
        for (size_t i = 0; i < flow->touched_count; i++) {
            FlowEntry *entry = find(flow, flow->touched[i]);
            if (entry == NULL) {
                continue;
            }
            FlowState before = entry->before, after = entry->state;
            if (handler != NULL && handler->problem != NULL) {
                if (before.status == FLOW_LIVE && after.status == FLOW_LIVE) {
                    if (before.tag != after.tag) {
                        handler->problem(handler->context, FLOW_CONFLICT, entry->slot,
                                         before.tag, after.tag);
                    }
                } else if (before.status != after.status) {
                    FlowProblem problem =
                        before.status == FLOW_NONE && after.status == FLOW_LIVE
                            ? FLOW_LOOP_ASSIGNED
                            : before.status == FLOW_LIVE && after.status == FLOW_NONE
                                  ? FLOW_LOOP_FREED
                                  : FLOW_LOOP_MAYBE;
                    if (frame.block) {
                        problem = problem == FLOW_LOOP_ASSIGNED ? FLOW_BLOCK_ASSIGNED
                                  : problem == FLOW_LOOP_FREED  ? FLOW_BLOCK_FREED
                                                                : FLOW_BLOCK_MAYBE;
                    }
                    handler->problem(handler->context, problem, entry->slot,
                                     (uint32_t)before.status, (uint32_t)after.status);
                }
            }
            settle(flow, handler, entry, before);
        }
        return;
    }

    if (frame.attempt) {
        /* It may have stopped anywhere, so a slot it changed is as it was
         * at some point inside: nothing is known of it, unless it was
         * unassigned before and is again at the end. */
        for (size_t i = 0; i < flow->touched_count; i++) {
            FlowEntry *entry = find(flow, flow->touched[i]);
            if (entry == NULL) {
                continue;
            }
            FlowState before = entry->before, after = entry->state;
            FlowState maybe = {FLOW_MAYBE, 0,
                               before.status != FLOW_NONE ? before.owner : after.owner};
            settle(flow, handler, entry,
                   before.status == FLOW_NONE && after.status == FLOW_NONE ? before : maybe);
        }
        return;
    }

    /* What the `then` part left joins the slots the `else` part changed. */
    for (size_t i = frame.saved_mark; frame.has_else && i < flow->saved_count; i++) {
        FlowEntry *entry = find(flow, flow->saved[i].slot);
        if (entry == NULL) {
            continue;
        }
        if (entry->stamp != flow->stamp) {
            touch(flow, entry);
            entry->before = entry->state;
        }
        entry->other = flow->saved[i].state;
    }
    if (frame.has_else) {
        flow->saved_count = frame.saved_mark;
    }
    for (size_t i = 0; i < flow->touched_count; i++) {
        FlowEntry *entry = find(flow, flow->touched[i]);
        if (entry != NULL) {
            settle(flow, handler, entry,
                   merge(handler, entry->slot, entry->other, entry->state));
        }
    }
}

bool flow_unchanged_since(Flow *flow, size_t depth, bool (*skip)(void *context, uint32_t slot),
                          void *context, uint32_t *slot)
{
    if (depth >= flow->frame_count) {
        return true;
    }
    flow->stamp++;
    /* The first change logged for a slot holds the state it had then. */
    for (size_t i = flow->frames[depth].log_mark; i < flow->log_count; i++) {
        FlowEntry *entry = find(flow, flow->log[i].slot);
        if (entry == NULL || entry->stamp == flow->stamp) {
            continue;
        }
        entry->stamp = flow->stamp;
        if (!same(entry->state, flow->log[i].state) && !skip(context, entry->slot)) {
            *slot = entry->slot;
            return false;
        }
    }
    return true;
}

void flow_each(const Flow *flow, void (*visit)(void *context, uint32_t slot, FlowState state),
               void *context)
{
    for (size_t i = 0; i < flow->capacity; i++) {
        if (flow->entries[i].slot != 0 && flow->entries[i].state.status != FLOW_NONE) {
            visit(context, flow->entries[i].slot, flow->entries[i].state);
        }
    }
}
