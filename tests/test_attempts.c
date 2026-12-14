/* Failures inside an attempt (specification.md 3.22): libfestrt keeps the
 * failure and comes back, leaving what it was given usable. The kits'
 * failures are run this way in their own tests. */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "festrt.h"

/* Takes the kept failure and checks its message; `line` is where it was. */
static void caught(const char *message, int64_t at)
{
    FestText kept = {NULL, 0, 0};
    int64_t line = -1;
    CHECK(festrt_failing());
    CHECK(festrt_take_failure(&kept, &line));
    CHECK(!festrt_failing());
    festrt_append_text(&kept, "", 1);
    CHECK_STR(kept.data != NULL ? kept.data : "", message);
    CHECK(line == at);
    festrt_text_free(&kept);
}

void test_attempts(void)
{
    FestText text = {NULL, 0, 0};
    int64_t line = 7;

    /* With nothing kept there is nothing to take, and nothing changes. */
    festrt_text_set(&text, "as it was", 9);
    CHECK(!festrt_failing());
    CHECK(!festrt_take_failure(&text, &line));
    CHECK(text.length == 9 && line == 7);

    festrt_catch(NULL, true);

    /* Conversions give their type's empty value. */
    CHECK(festrt_text_to_integer("twelve", 6, 3) == 0);
    caught("can't convert 'twelve' to an integer.", 3);
    CHECK(festrt_text_to_decimal("", 0, 4) == 0);
    caught("can't convert '' to a decimal.", 4);
    CHECK(!festrt_text_to_boolean("yes", 3, 5));
    caught("can't convert 'yes' to a boolean.", 5);
    CHECK(festrt_decimal_to_integer(1e30, 6) == 0);
    caught("1e+30 is too large for an integer.", 6);
    festrt_fail_divide(8);
    caught("can't divide by zero.", 8);
    festrt_fail_overflow(9);
    caught("the result is too large for an integer.", 9);

    /* The first failure is the one that is kept. */
    (void)festrt_text_to_integer("a", 1, 10);
    (void)festrt_text_to_integer("b", 1, 11);
    caught("can't convert 'a' to an integer.", 10);

    /* A group is left as it was. */
    FestGroup group = {NULL, 0, 0, 0, 0};
    festrt_group_assign(&group, 2);
    festrt_group_add_bits(&group, 5);
    festrt_group_remove(&group, 2, 12);
    caught("the group has no item 2: it holds 1.", 12);
    festrt_group_remove(&group, 0, 13);
    caught("the group has no item 0: it holds 1.", 13);
    CHECK(festrt_group_count(&group) == 1);
    FestGroup things = {NULL, 0, 0, 0, 0};
    FestThing *slot = NULL;
    festrt_group_assign(&things, 6);
    festrt_group_extract(&things, 1, &slot, 14);
    caught("the group has no item 1: it holds 0.", 14);
    CHECK(slot == NULL);
    festrt_group_free(&things);
    festrt_group_free(&group);

    /* Files: the text read into is left alone. */
    festrt_path_read("build/no_such_file.txt", 22, &text, 15);
    caught("can't read build/no_such_file.txt: it doesn't exist.", 15);
    CHECK(text.length == 9 && memcmp(text.data, "as it was", 9) == 0);
    festrt_path_write("build/no_such_folder/out.txt", 28, "x", 1, false, 16);
    caught("can't write build/no_such_folder/out.txt: its folder doesn't exist.", 16);
    festrt_path_read("", 0, &text, 17);
    caught("the path is empty.", 17);
    festrt_path_write("", 0, "x", 1, true, 18);
    caught("the path is empty.", 18);
    festrt_path_read("build", 5, &text, 19);
    caught("can't read build: it is a folder.", 19);

    /* What a kit reports is kept the same way. */
    festrt_fail(20, "a kit's own message.");
    caught("a kit's own message.", 20);

    festrt_catch(NULL, false);
    CHECK(!festrt_failing());

    /* `on error`: with no failure kept there is nothing to hand over, a
     * context that is no run of the block reads an empty failure, and a
     * wait with no context finds nothing failed. */
    festrt_uncaught(NULL, 0);
    festrt_error_text(NULL, &text, false);
    CHECK(text.length == 0);
    festrt_error_text(NULL, &text, true);
    CHECK(text.length == 1 && text.data[0] == '0');
    festrt_wait_failed(NULL, 3, 21);
    CHECK(!festrt_failing());
    festrt_text_free(&text);
}
