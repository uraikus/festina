/* Contexts: the main program and each non-blocking block, and the rules
 * that keep them apart (specification.md 3.15). Phase 2 and the loader feed
 * a program's instructions through one of these in order, and get back
 * every `wait for`, `lock` and `unlock` that breaks a rule, and every use
 * of a shared slot that needs a lock and has none. */
#ifndef FESTINA_CONTEXTS_H
#define FESTINA_CONTEXTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flow.h"

typedef enum {
    CONTEXT_WAIT_UNKNOWN,    /* WAIT names no NONBLOCKING instruction above it */
    CONTEXT_WAIT_OTHER,      /* the block was started by another context, or
                                is the one the WAIT is inside; `other_index`
                                is the block's NONBLOCKING instruction */
    CONTEXT_WAIT_LOCKED,     /* a wait while `slot` is locked */
    CONTEXT_LOCK_HELD,       /* a lock while `slot` is held; `other_slot` is
                                the first slot it asks for */
    CONTEXT_LOCK_TWICE,      /* `slot` is named twice in one lock */
    CONTEXT_UNLOCK_NOT_HELD, /* `slot` isn't locked there */
    CONTEXT_UNLOCK_OUTSIDE,  /* `slot` was locked outside the `if` or loop that
                                unlocks it */
    CONTEXT_LOCK_LEFT,       /* `slot` is still locked where a block ends */
    CONTEXT_LOCK_NEVER,      /* `slot`, locked at `index`, is held when the
                                program ends */
    CONTEXT_NEEDS_LOCK,      /* a use of `slot` another context can meet,
                                outside a lock */
    CONTEXT_FREED_IN_USE,    /* `slot` is freed while a block that uses it
                                may be running */
    /* The rules of requests (3.16). */
    CONTEXT_THE_OUTSIDE,         /* a request property read outside `on request` */
    CONTEXT_RESPOND_OUTSIDE,     /* a response outside `on request` */
    CONTEXT_SET_OUTSIDE,         /* the http code or a header set outside it */
    CONTEXT_RESPOND_IN_BLOCK,    /* a response in a non-blocking block inside it */
    CONTEXT_SET_IN_BLOCK,        /* the http code or a header set in such a block */
    CONTEXT_RESPOND_TWICE,       /* a response where one has been sent */
    CONTEXT_RESPOND_MAYBE_TWICE, /* … where one may have been sent */
    CONTEXT_RESPOND_IN_LOOP,     /* a response in a loop, reported where the loop ends */
    CONTEXT_RESPOND_MISSING,     /* a path through `on request` with no response */
    CONTEXT_SET_AFTER_RESPONSE,  /* the http code or a header set after the response */
    CONTEXT_REQUEST_TWICE,       /* a second `on request`; `other_index` is the first */
    CONTEXT_REQUEST_INSIDE,      /* `on request` inside another block */
    /* The rules of `on error` (3.22). */
    CONTEXT_ERROR_TWICE,         /* a second `on error`; `other_index` is the first */
    CONTEXT_ERROR_INSIDE,        /* `on error` inside another block */
    CONTEXT_ERROR_OUTSIDE,       /* the failure's message or line read outside it */
    CONTEXT_PORT_UNANSWERED,     /* a port is opened, at `index`, in a program with
                                    no `on request` */
    CONTEXT_ROUTE_INSIDE,        /* `on route` inside another block */
    CONTEXT_USE_ROUTE_OUTSIDE,   /* `use route` anywhere but in `on request` itself */
    CONTEXT_USE_WITHOUT_ROUTES,  /* `use route`, at `index`, with no `on route` */
    CONTEXT_ROUTES_UNUSED        /* an `on route`, at `index`, and no `use route` */
} ContextProblem;

typedef void (*ContextReport)(void *context, ContextProblem problem, size_t index,
                              uint32_t slot, uint32_t other_slot, size_t other_index);

typedef struct ContextBlock ContextBlock;
typedef struct ContextFrame ContextFrame;
typedef struct ContextUse ContextUse;

typedef struct {
    ContextReport report;
    void *report_context;
    size_t now; /* the instruction being read */

    ContextBlock *blocks; /* every non-blocking block, in the order they start */
    size_t block_count, block_capacity;
    ContextFrame *frames; /* the contexts that are open; the first is the main program */
    size_t frame_count, frame_capacity;
    uint32_t *held; /* the slots each open context has locked, innermost last */
    size_t held_count, held_capacity;
    size_t *opened; /* where each open `if` and loop starts */
    bool *loops;    /* and whether it is a loop */
    size_t open_count, open_capacity;
    ContextUse *uses;
    size_t use_count, use_capacity;

    Flow running; /* which of the current context's blocks may be running */
    Flow owners;  /* the context each assigned slot belongs to */
    uint32_t *pending; /* blocks whose state a closing loop changed */
    size_t pending_count, pending_capacity;
    bool used; /* a concurrency instruction has been read */
    /* Blocks that may be running where a STOP_LOOP leaves a loop, as pairs:
     * the loop's opening instruction, then the block's key. */
    size_t *carried;
    size_t carried_count, carried_capacity;
    size_t request_frame; /* how many contexts are open inside `on request`, itself
                             included, plus where it sits; 0 outside it */
    size_t request_at;    /* the ON_REQUEST instruction, once one has been read */
    bool has_request;
    size_t error_frame; /* how many contexts are open in `on error`, itself included; 0
                           outside it */
    size_t error_at;    /* the ON_ERROR instruction, once one has been read */
    bool has_error;
    bool has_port;
    bool in_route;   /* the block being answered in is a route's */
    bool has_route, has_use;
    size_t route_at, use_at; /* the first ON_ROUTE and the first USE_ROUTE */
    size_t port_at; /* the first OPEN_PORT instruction */
    bool out_of_memory;
} Contexts;

void contexts_init(Contexts *contexts, ContextReport report, void *report_context);
void contexts_free(Contexts *contexts);

/* Reads instruction `index`. The caller has checked its operands. */
void contexts_instruction(Contexts *contexts, size_t index, uint16_t opcode, uint16_t flags,
                          const uint64_t *operands, size_t count);

/* Reports what can only be known once every instruction has been read:
 * `count` is how many there were. */
void contexts_finish(Contexts *contexts, size_t count);

/* Whether any instruction read so far was a concurrency one. */
bool contexts_used(const Contexts *contexts);

#endif
