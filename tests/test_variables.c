/* Named-variable registration (specification.md 3.1, 5.2 and 5.7). */
#include <string.h>

#include "check.h"
#include "variables.h"

static VariableRegistry registry;
static Diagnostics diagnostics;
static size_t returned;

static void reg(const char *source)
{
    diagnostics_free(&diagnostics);
    diagnostics_init(&diagnostics);
    returned = register_variables("app.fest", source, strlen(source), &registry, &diagnostics);
}

/* The ID of a name, or 0 when it isn't registered. */
static uint32_t id_of(const char *name)
{
    const Variable *variable = variables_find(&registry, name, strlen(name));
    return variable ? variable->id : 0;
}

static void names_in_first_use_order(void)
{
    reg("assign $counter as a number\nassign $greeting as text\nset $counter to 32\n");
    CHECK(diagnostics.count == 0);
    CHECK(registry.count == 2);
    CHECK(id_of("counter") == 1);
    CHECK(id_of("greeting") == 2);
    CHECK(registry.highest_id == 2);
    CHECK(id_of("missing") == 0);
    const Variable *greeting = variables_find(&registry, "greeting", 8);
    CHECK(greeting != NULL && greeting->line == 2);
}

static void numbers_are_reserved_first(void)
{
    /* memory 1 is written after $a is used, and is still reserved first. */
    reg("set $a to 1\nset memory 1 to x\nset memory 3 to y\nset $b to 2\nset $c to 3\n");
    CHECK(diagnostics.count == 0);
    CHECK(id_of("a") == 2);
    CHECK(id_of("b") == 4);
    CHECK(id_of("c") == 5);
    CHECK(registry.highest_id == 5);
    CHECK(variables_is_reserved(&registry, 1));
    CHECK(variables_is_reserved(&registry, 3));
    CHECK(!variables_is_reserved(&registry, 2));

    reg("print memory 10\nprint memory 10\nset $a to 1\n");
    CHECK(id_of("a") == 1);
    CHECK(registry.highest_id == 10);
    CHECK(registry.reserved_count == 1);

    reg("print MEMORY 007\nset $a to 1\nset $b to 1\n");
    CHECK(variables_is_reserved(&registry, 7));
    CHECK(id_of("b") == 2);
}

static void names_ignore_case(void)
{
    reg("set $Total to 1\nprint $total\nprint $TOTAL\n");
    CHECK(registry.count == 1);
    CHECK(id_of("total") == 1);
    CHECK(id_of("ToTaL") == 1);
    CHECK_STR(registry.count ? registry.items[0].name : NULL, "Total");
}

static void name_shapes(void)
{
    reg("print $_x\nprint $user_2\nprint $5\nprint $\nprint $name's\n");
    CHECK(registry.count == 3);
    CHECK(id_of("_x") == 1);
    CHECK(id_of("user_2") == 2);
    CHECK(id_of("name") == 3);
    CHECK(id_of("5") == 0);
}

static void names_inside_words(void)
{
    reg("query insert into users (name) values ($name)\n"
        "request delete https://api.example.com/users/$id\n"
        "print $a$b\n");
    CHECK(registry.count == 4);
    CHECK(id_of("name") == 1);
    CHECK(id_of("id") == 2);
    CHECK(id_of("a") == 3);
    CHECK(id_of("b") == 4);
}

static void what_does_not_count(void)
{
    reg("comment $ghost lives in memory 9\n"
        "print '$quoted and memory 8'\n"
        "print It costs $$five\n"
        "set $real to 1\n");
    CHECK(diagnostics.count == 0);
    CHECK(registry.count == 1);
    CHECK(id_of("real") == 1);
    CHECK(registry.reserved_count == 0);
}

static void block_quotes(void)
{
    reg("set $note to block quote\n"
        "Hello $name? It costs $$5 or $$price, see memory 7.\n"
        "  end quote\n"
        "print $after\n");
    CHECK(diagnostics.count == 0);
    CHECK(registry.count == 3);
    CHECK(id_of("note") == 1);
    CHECK(id_of("name") == 2);
    CHECK(id_of("after") == 3);
    CHECK(id_of("price") == 0);
    CHECK(registry.reserved_count == 0);
}

static void line_endings(void)
{
    reg("set $a to 1\r\nset memory 1 to 2\r\nset $b to 3\r\n");
    CHECK(id_of("a") == 2);
    CHECK(id_of("b") == 3);
}

static void bad_slot_numbers(void)
{
    reg("print memory 1\nprint memory 0\n");
    CHECK(returned == 1);
    CHECK_STR(diagnostics.count ? diagnostics.items[0] : NULL,
              "app.fest, line 2: \"memory 0\" isn't a slot. Slots are numbered from 1 to "
              "4294967295.");
    reg("print memory -1\n");
    CHECK_STR(diagnostics.count ? diagnostics.items[0] : NULL,
              "app.fest, line 1: \"memory -1\" isn't a slot. Slots are numbered from 1 to "
              "4294967295.");
    reg("print memory 3.5\n");
    CHECK(diagnostics.count == 1);
    reg("print memory 4294967296\n");
    CHECK(diagnostics.count == 1);
    reg("print memory 99999999999999999999999999\n");
    CHECK(diagnostics.count == 1);

    reg("print memory 4294967295\nset $a to 1\n");
    CHECK(diagnostics.count == 0);
    CHECK(id_of("a") == 1);
    CHECK(registry.highest_id == 4294967295u);
}

static void registering_again_starts_over(void)
{
    reg("set $a to 1\nprint memory 5\n");
    reg("set $z to 1\n");
    CHECK(registry.count == 1);
    CHECK(id_of("a") == 0);
    CHECK(id_of("z") == 1);
    CHECK(registry.highest_id == 1);

    reg("");
    CHECK(registry.count == 0);
    CHECK(registry.highest_id == 0);
}

void test_variables(void)
{
    variables_init(&registry);
    diagnostics_init(&diagnostics);
    names_in_first_use_order();
    numbers_are_reserved_first();
    names_ignore_case();
    name_shapes();
    names_inside_words();
    what_does_not_count();
    block_quotes();
    line_endings();
    bad_slot_numbers();
    registering_again_starts_over();
    diagnostics_free(&diagnostics);
    variables_free(&registry);
}
