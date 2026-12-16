/* Definite assignment through branches and loops (specification.md 3.9
 * and 3.12). */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "flow.h"

static Flow flow;
static char problems[256];
static int changes;

static void problem(void *context, FlowProblem what, uint32_t slot, uint32_t first,
                    uint32_t second)
{
    (void)context;
    static const char *const names[] = {"conflict",       "assigned",    "freed",      "maybe",
                                        "block-assigned", "block-freed", "block-maybe"};
    size_t used = strlen(problems);
    snprintf(problems + used, sizeof problems - used, "%s %u %u %u;", names[what],
             (unsigned)slot, (unsigned)first, (unsigned)second);
}

static void changed(void *context, uint32_t slot, FlowState state)
{
    (void)context;
    (void)slot;
    (void)state;
    changes++;
}

static const FlowHandler handler = {NULL, problem, changed};

static void begin(void)
{
    flow_free(&flow);
    flow_init(&flow);
    problems[0] = '\0';
    changes = 0;
}

static int is(uint32_t slot, FlowStatus status, uint32_t tag)
{
    FlowState state = flow_get(&flow, slot);
    return state.status == status && (status != FLOW_LIVE || state.tag == tag);
}

static void straight_line(void)
{
    begin();
    CHECK(is(1, FLOW_NONE, 0));
    flow_set(&flow, 1, FLOW_LIVE, 7);
    CHECK(is(1, FLOW_LIVE, 7));
    flow_set(&flow, 1, FLOW_NONE, 0);
    CHECK(is(1, FLOW_NONE, 0));
    CHECK(flow_depth(&flow) == 0);
    CHECK(!flow_in_if_without_else(&flow));
}

static void if_without_else(void)
{
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_if(&flow);
    CHECK(flow_depth(&flow) == 1 && flow_in_if_without_else(&flow));
    flow_set(&flow, 2, FLOW_LIVE, 3); /* assigned on one path only */
    flow_set(&flow, 1, FLOW_NONE, 0); /* freed on one path only */
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_MAYBE, 0));
    CHECK(is(2, FLOW_MAYBE, 0));
    CHECK_STR(problems, "");
    CHECK(changes == 2);

    /* Freed and assigned again with the same tag: nothing changed. */
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_LIVE, 2));
    CHECK(changes == 0);

    /* Assigned again with another tag: the two must agree. */
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_set(&flow, 1, FLOW_LIVE, 5);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_LIVE, 5));
    CHECK_STR(problems, "conflict 1 2 5;");
}

static void if_and_else(void)
{
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_set(&flow, 2, FLOW_LIVE, 3);
    flow_set(&flow, 3, FLOW_LIVE, 4);
    flow_else(&flow, &handler);
    CHECK(!flow_in_if_without_else(&flow));
    /* The else part starts from the state before the if. */
    CHECK(is(1, FLOW_LIVE, 2));
    CHECK(is(2, FLOW_NONE, 0));
    CHECK(changes == 3);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_set(&flow, 2, FLOW_LIVE, 3);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_NONE, 0));  /* freed by both */
    CHECK(is(2, FLOW_LIVE, 3));  /* assigned by both */
    CHECK(is(3, FLOW_MAYBE, 0)); /* assigned by one */
    CHECK_STR(problems, "");
    CHECK(flow_depth(&flow) == 0);

    begin();
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_LIVE, 1);
    flow_else(&flow, &handler);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_LIVE, 2));
    CHECK_STR(problems, "conflict 1 1 2;");
}

static void nested_blocks(void)
{
    /* An inner if and else both assign; the outer if has no else. */
    begin();
    flow_if(&flow);
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_else(&flow, &handler);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_LIVE, 2));
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_MAYBE, 0));

    /* else if … else: every path assigns. */
    begin();
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_else(&flow, &handler);
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_else(&flow, &handler);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_end(&flow, &handler);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_LIVE, 2));
    CHECK_STR(problems, "");

    /* A change made and undone deep inside leaves no trace outside. */
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_if(&flow);
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_MAYBE, 0));
    flow_else(&flow, &handler);
    CHECK(is(1, FLOW_LIVE, 2));
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_MAYBE, 0));
}

/* A non-blocking block's body, like a loop's, leaves every slot as it found
 * it, and knows which slots are its own (3.15). */
static void blocks(void)
{
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    CHECK(flow_owned(&flow, 1) && flow_owned(&flow, 9));
    flow_block(&flow);
    CHECK(!flow_owned(&flow, 1)); /* assigned outside */
    CHECK(flow_owned(&flow, 2));  /* not assigned at all */
    flow_set(&flow, 2, FLOW_LIVE, 3);
    CHECK(flow_owned(&flow, 2));
    flow_block(&flow);
    CHECK(!flow_owned(&flow, 2) && !flow_owned(&flow, 1));
    flow_set(&flow, 3, FLOW_LIVE, 4);
    flow_if(&flow);
    flow_set(&flow, 4, FLOW_LIVE, 5);
    flow_end(&flow, &handler);
    flow_end(&flow, &handler);
    CHECK(strstr(problems, "block-assigned 3 0 1;") != NULL);
    CHECK(strstr(problems, "block-maybe 4 0 2;") != NULL);
    CHECK(flow_owned(&flow, 2) && !flow_owned(&flow, 1)); /* back in the outer block */
    flow_set(&flow, 2, FLOW_NONE, 0);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_end(&flow, &handler);
    CHECK(strstr(problems, "block-freed 1 1 0;") != NULL);
    CHECK(strstr(problems, " 2 ") == NULL);
    CHECK(is(1, FLOW_LIVE, 2) && is(2, FLOW_NONE, 0) && flow_owned(&flow, 1));

    /* A slot keeps its owner through a change of tag and through branches. */
    begin();
    flow_block(&flow);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_if(&flow);
    flow_set(&flow, 1, FLOW_LIVE, 3);
    flow_else(&flow, &handler);
    flow_end(&flow, &handler);
    flow_block(&flow);
    CHECK(!flow_owned(&flow, 1));
    flow_end(&flow, &handler);
    CHECK(flow_owned(&flow, 1));
}

static void loops(void)
{
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_while(&flow);
    CHECK(!flow_in_if_without_else(&flow));
    flow_set(&flow, 2, FLOW_LIVE, 3);
    flow_set(&flow, 2, FLOW_NONE, 0);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_LIVE, 2) && is(2, FLOW_NONE, 0));
    CHECK_STR(problems, "");

    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_while(&flow);
    flow_set(&flow, 2, FLOW_LIVE, 3); /* never freed */
    flow_set(&flow, 1, FLOW_NONE, 0); /* freed, though assigned outside */
    flow_if(&flow);
    flow_set(&flow, 3, FLOW_LIVE, 4);
    flow_end(&flow, &handler);
    flow_end(&flow, &handler);
    /* Each comes with the slot's status before the body and after it. */
    CHECK(strstr(problems, "assigned 2 0 1;") != NULL);
    CHECK(strstr(problems, "freed 1 1 0;") != NULL);
    CHECK(strstr(problems, "maybe 3 0 2;") != NULL);
    /* After the loop, each slot is as it was before it. */
    CHECK(is(1, FLOW_LIVE, 2) && is(2, FLOW_NONE, 0) && is(3, FLOW_NONE, 0));

    /* Freed and assigned again in the body, with another tag. */
    begin();
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_while(&flow);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_set(&flow, 1, FLOW_LIVE, 9);
    flow_end(&flow, &handler);
    CHECK_STR(problems, "conflict 1 2 9;");
    CHECK(is(1, FLOW_LIVE, 2));

    /* A loop inside an if: the loop leaves nothing, so neither does the if. */
    begin();
    flow_if(&flow);
    flow_while(&flow);
    flow_set(&flow, 1, FLOW_LIVE, 2);
    flow_set(&flow, 1, FLOW_NONE, 0);
    flow_end(&flow, &handler);
    flow_end(&flow, &handler);
    CHECK(is(1, FLOW_NONE, 0));
    CHECK(changes == 0);
}

static void many_slots(void)
{
    begin();
    for (uint32_t slot = 1; slot <= 2000; slot++) {
        flow_set(&flow, slot * 7919u, FLOW_LIVE, slot);
    }
    flow_if(&flow);
    for (uint32_t slot = 1; slot <= 2000; slot += 2) {
        flow_set(&flow, slot * 7919u, FLOW_NONE, 0);
    }
    flow_end(&flow, &handler);
    int right = 1;
    for (uint32_t slot = 1; slot <= 2000; slot++) {
        right = right && (slot % 2 == 1 ? is(slot * 7919u, FLOW_MAYBE, 0)
                                        : is(slot * 7919u, FLOW_LIVE, slot));
    }
    CHECK(right);
    CHECK(changes == 1000);
    CHECK(!flow.out_of_memory);
    /* Closing or continuing a block that isn't open does nothing. */
    flow_end(&flow, &handler);
    flow_else(&flow, &handler);
    CHECK(flow_depth(&flow) == 0);
}

void test_flow(void)
{
    flow_init(&flow);
    straight_line();
    if_without_else();
    if_and_else();
    nested_blocks();
    loops();
    blocks();
    many_slots();
    flow_free(&flow);
}
