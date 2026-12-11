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
} FlowState;

typedef enum {
    FLOW_CONFLICT,      /* assigned on both paths, with different tags */
    FLOW_LOOP_ASSIGNED, /* assigned in a loop body and not freed by its end */
    FLOW_LOOP_FREED,    /* assigned before a loop and freed by its body's end */
    FLOW_LOOP_MAYBE     /* its state at a loop body's end is uncertain */
} FlowProblem;

typedef struct {
    void *context;
    /* A problem where paths meet. For FLOW_CONFLICT, `first` is the earlier
     * path's tag and `second` the later one's; the slot keeps `second`. */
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
/* Closes the innermost block, an `if` or a loop. */
void flow_end(Flow *flow, const FlowHandler *handler);

/* Calls `visit` for every slot that is or may be assigned. */
void flow_each(const Flow *flow, void (*visit)(void *context, uint32_t slot, FlowState state),
               void *context);

#endif
