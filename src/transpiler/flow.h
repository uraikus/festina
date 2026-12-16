/* Definite assignment: each slot's state as it flows through `if`, `else`
 * and loops (specification.md 3.9 and 3.12). The transpiler's passes, the
 * loader and nothing else decide whether a slot is assigned; they all use
 * these rules.
 *
 * A slot is not assigned, assigned, or assigned on some paths only. An
 * assigned slot carries a tag its user chooses: a type, or the number of
 * the assign that made it. */
#ifndef FESTINA_FLOW_H
#define FESTINA_FLOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { FLOW_NONE, FLOW_LIVE, FLOW_MAYBE } FlowStatus;

typedef struct {
    FlowStatus status;
    uint32_t tag; /* for FLOW_LIVE */
    uint32_t owner; /* the non-blocking block it was assigned in; 0 for none */
} FlowState;

typedef enum {
    FLOW_CONFLICT,      /* assigned on both paths, with different tags */
    FLOW_LOOP_ASSIGNED, /* assigned in a loop body and not freed by its end */
    FLOW_LOOP_FREED,    /* assigned before a loop and freed by its body's end */
    FLOW_LOOP_MAYBE,    /* its state at a loop body's end is uncertain */
    /* The same three where a non-blocking block ends (3.15). */
    FLOW_BLOCK_ASSIGNED,
    FLOW_BLOCK_FREED,
    FLOW_BLOCK_MAYBE
} FlowProblem;

typedef struct {
    void *context;
    /* A problem where paths meet. For FLOW_CONFLICT, `first` is the earlier
     * path's tag and `second` the later one's; the slot keeps `second`. For
     * the others they are the slot's FlowStatus where the body began and
     * where it ended. */
    void (*problem)(void *context, FlowProblem problem, uint32_t slot, uint32_t first,
                    uint32_t second);
    /* The slot's state changed where paths part or meet, rather than by
     * flow_set. May be NULL. */
    void (*changed)(void *context, uint32_t slot, FlowState state);
} FlowHandler;

typedef struct FlowEntry FlowEntry;
typedef struct FlowFrame FlowFrame;
typedef struct FlowChange FlowChange;

typedef struct {
    FlowEntry *entries; /* a hash table; capacity is a power of two */
    size_t capacity, used;
    FlowChange *log; /* every change, with the state it replaced */
    size_t log_count, log_capacity;
    FlowChange *saved; /* states at the end of `then` parts still open */
    size_t saved_count, saved_capacity;
    FlowFrame *frames;
    size_t frame_count, frame_capacity;
    uint32_t *touched; /* scratch: the slots a closing block changed */
    size_t touched_count, touched_capacity;
    uint32_t stamp;
    uint32_t block;  /* the innermost open non-blocking block; 0 for none */
    uint32_t blocks; /* how many have been opened */
    bool out_of_memory;
} Flow;

void flow_init(Flow *flow);
void flow_free(Flow *flow);

FlowState flow_get(const Flow *flow, uint32_t slot);
void flow_set(Flow *flow, uint32_t slot, FlowStatus status, uint32_t tag);

/* How many blocks are open, and whether the innermost is an `if` that has
 * had no `else` yet. */
size_t flow_depth(const Flow *flow);
bool flow_in_if_without_else(const Flow *flow);

void flow_if(Flow *flow);
/* The innermost block must be an `if` without an `else`. */
void flow_else(Flow *flow, const FlowHandler *handler);
void flow_while(Flow *flow);
/* Opens a non-blocking block. Like a loop's body, it must leave every slot
 * as it found it. */
void flow_block(Flow *flow);
/* Opens an attempt (3.22). It may stop at any of its statements, so a slot
 * it assigns or frees is assigned on some paths only once it closes,
 * unless the slot was unassigned before it and is unassigned at its end:
 * what such a slot holds when the attempt fails, the attempt frees. */
void flow_attempt(Flow *flow);
/* Whether the slot isn't assigned, or was assigned in the innermost open
 * non-blocking block: only then may that block assign or free it. */
bool flow_owned(const Flow *flow, uint32_t slot);
/* Closes the innermost block: an `if`, a loop or a non-blocking block. */
void flow_end(Flow *flow, const FlowHandler *handler);

/* Whether every slot is as it was when the block at depth `depth` opened:
 * what a `stop loop` needs of the loop it leaves, since the code after the
 * loop takes the slots as the loop found them. `depth` is what flow_depth
 * gave just before that block was opened. Slots that `skip` answers true
 * for aren't looked at: the ones the loops inside it gave their items,
 * which end with those loops. When not, `*slot` is one that differs. */
bool flow_unchanged_since(Flow *flow, size_t depth, bool (*skip)(void *context, uint32_t slot),
                          void *context, uint32_t *slot);

/* Calls `visit` for every slot that is or may be assigned. */
void flow_each(const Flow *flow, void (*visit)(void *context, uint32_t slot, FlowState state),
               void *context);

#endif
