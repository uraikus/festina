/* Reading and writing JSON, and things and groups inside one another
 * (specification.md 3.19 and 3.21), in the runtime and the json kit. What
 * stops a program is in the run cases, since a failure ends the process. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "check.h"
#include "festkit_json.h"
#include "festrt.h"

/* Reads `json` into a thing and checks it writes back as `expected`. */
static void object(const char *json, const char *expected)
{
    FestThing *thing = NULL;
    FestText text = {NULL, 0, 0};
    festkit_json_to_thing(json, strlen(json), &thing, 0);
    festkit_json_from_thing(thing, &text);
    CHECK(text.length == strlen(expected) && memcmp(text.data, expected, text.length) == 0);
    if (text.length != strlen(expected) || memcmp(text.data, expected, text.length) != 0) {
        fprintf(stderr, "    got %.*s\n", (int)text.length, text.data);
    }
    festrt_thing_free(&thing);
    festrt_text_free(&text);
}

/* The same for a list into a group that holds `item` (0 for any). */
static void list(const char *json, uint32_t item, const char *expected)
{
    FestGroup group = {NULL, 0, 0, item, 0};
    FestText text = {NULL, 0, 0};
    festkit_json_to_group(json, strlen(json), &group, 0);
    festkit_json_from_group(&group, &text);
    CHECK(text.length == strlen(expected) && memcmp(text.data, expected, text.length) == 0);
    if (text.length != strlen(expected) || memcmp(text.data, expected, text.length) != 0) {
        fprintf(stderr, "    got %.*s\n", (int)text.length, text.data);
    }
    CHECK(item == 0 || group.item == item);
    festrt_group_free(&group);
    festrt_text_free(&text);
}

static void reading(void)
{
    object("{}", "{}");
    object(" \t\r\n{ \"a\" : 1 , \"b\" : [ ] }\n", "{\"a\":1,\"b\":[]}");
    object("{\"a\":null,\"b\":2}", "{\"b\":2}");
    object("{\"a\":1,\"a\":2}", "{\"a\":2}");                  /* the later one stays */
    object("{\"a\":1,\"A\":2}", "{\"a\":1,\"A\":2}");          /* both spellings are kept */
    object("{\"\":1,\"a b\":2,\"and\":3}", "{\"\":1,\"a b\":2,\"and\":3}");
    object("{\"n\":[0,-0,1e2,1E+2,1.5e-1,-7,9223372036854775807,-9223372036854775808]}",
           "{\"n\":[0,0,100,100,0.15,-7,9223372036854776000,-9223372036854776000]}");
    object("{\"n\":[0,-7,9223372036854775807,-9223372036854775808],\"m\":9223372036854775808}",
           "{\"n\":[0,-7,9223372036854775807,-9223372036854775808],\"m\":9223372036854776000}");
    object("{\"s\":\"\\\"\\\\\\/\\b\\f\\n\\r\\t\\u00e9\\u20AC\\ud83d\\ude00\"}",
           "{\"s\":\"\\\"\\\\/\\u0008\\u000c\\n\\r\\t\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\"}");
    object("{\"a\":{\"b\":{\"c\":[{\"d\":[[1],[2,3]]}]}}}",
           "{\"a\":{\"b\":{\"c\":[{\"d\":[[1],[2,3]]}]}}}");
    object("{\"t\":true,\"f\":false,\"x\":\"\"}", "{\"t\":true,\"f\":false,\"x\":\"\"}");

    list("[]", 0, "[]");
    list("[]", 2, "[]");
    list("[1,2,3]", 2, "[1,2,3]");
    list("[1,2,3]", 3, "[1,2,3]");
    list("[1,2.5]", 0, "[1,2.5]"); /* whole numbers so far become decimals */
    list("[1.5,2]", 0, "[1.5,2]");
    list("[\"a\",\"\"]", 1, "[\"a\",\"\"]");
    list("[true,false]", 4, "[true,false]");
    list("[{\"a\":1},{}]", 6, "[{\"a\":1},{}]");
    list("[[],[1],[[2]]]", 7, "[[],[1],[[2]]]");
    list(" [ 1 ] ", 0, "[1]");

    /* Deep enough to matter, and still inside the limit. */
    char deep[512];
    size_t at = 0;
    for (int i = 0; i < 150; i++) {
        deep[at++] = '[';
    }
    for (int i = 0; i < 150; i++) {
        deep[at++] = ']';
    }
    deep[at] = '\0';
    list(deep, 0, deep);

    /* The text may be the slot's own, and the old value goes. */
    FestThing *thing = NULL;
    FestText text = {NULL, 0, 0};
    const char *holder = "{\"j\":\"{\\\"k\\\":5}\"}";
    festkit_json_to_thing(holder, strlen(holder), &thing, 0);
    festkit_json_get_thing(thing, "J", 1, &thing, 0);
    CHECK(festrt_thing_get_integer(thing, "k", 1, 0) == 5);
    festrt_thing_free(&thing);
    FestGroup group = {NULL, 0, 0, 1, 0};
    festrt_group_add_text(&group, "[\"x\",\"y\"]", 9);
    festkit_json_to_group(((FestText *)group.items)[0].data, 9, &group, 0);
    CHECK(festrt_group_count(&group) == 2);
    festrt_group_free(&group);
    festrt_text_free(&text);
}

static void nesting(void)
{
    FestThing *user = NULL, *address = NULL, *seen = NULL;
    FestGroup tags = {NULL, 0, 0, 1, 0}, copy = {NULL, 0, 0, 1, 0};
    FestText text = {NULL, 0, 0};
    festrt_thing_assign(&user);
    festrt_thing_assign(&address);
    festrt_thing_set_text(address, "city", 4, "Paris", 5, 0);
    festrt_thing_set_thing(user, "Address", 7, address, 0);
    CHECK(address->references == 2);
    festrt_thing_set_thing(user, "address", 7, address, 0); /* again: still held once more */
    CHECK(address->references == 2 && user->count == 1);

    /* A path reads through, ignoring case, and sets through. */
    festrt_thing_get_text(user, "ADDRESS.City", 12, &text, 0);
    CHECK(text.length == 5 && memcmp(text.data, "Paris", 5) == 0);
    festrt_thing_set_bits(user, "address.zip", 11, 2, 75001, 0);
    CHECK(festrt_thing_get_integer(address, "zip", 3, 0) == 75001);
    CHECK(festrt_thing_has(user, "address.zip", 11, 0) && !festrt_thing_has(user, "a.b", 3, 0));
    festrt_thing_get_text(user, "nothing.here.at.all", 19, &text, 0);
    CHECK(text.length == 0); /* a missing name on the way is a missing property */
    CHECK(festrt_thing_compare_number(user, "address.zip", 11, 75001, false, 0) == 0);

    /* Reading a thing out shares it; a missing one gives an empty thing. */
    festrt_thing_get_thing(user, "address", 7, &seen, 0);
    CHECK(seen == address && address->references == 3);
    festrt_thing_get_thing(user, "missing", 7, &seen, 0);
    CHECK(seen != address && festrt_thing_empty(seen) && address->references == 2);

    /* A group goes in as a copy, and comes out as one. */
    festrt_group_add_text(&tags, "a", 1);
    festrt_thing_set_group(user, "tags", 4, &tags, 0);
    festrt_group_add_text(&tags, "b", 1);
    festrt_thing_get_group(user, "tags", 4, &copy, 0);
    CHECK(festrt_group_count(&copy) == 1 && festrt_group_count(&tags) == 2);
    festrt_thing_get_group(user, "none", 4, &copy, 0);
    CHECK(festrt_group_count(&copy) == 0 && copy.item == 1);
    festrt_text_free(&text);
    festkit_json_from_thing(user, &text);
    const char *expected = "{\"Address\":{\"city\":\"Paris\",\"zip\":75001},\"tags\":[\"a\"]}";
    CHECK(text.length == strlen(expected) && memcmp(text.data, expected, text.length) == 0);

    /* Whole numbers come out of a property into a group of decimals. */
    FestGroup whole = {NULL, 0, 0, 2, 0}, parts = {NULL, 0, 0, 3, 0};
    festrt_group_add_bits(&whole, 4);
    festrt_thing_set_group(user, "n", 1, &whole, 0);
    festrt_thing_get_group(user, "n", 1, &parts, 0);
    double four;
    memcpy(&four, parts.items, sizeof four);
    CHECK(festrt_group_count(&parts) == 1 && four == 4.0);

    /* Replacing a property lets go of what it held, and clearing a thing
     * zeroes only what nothing else holds. */
    festrt_thing_set_bits(user, "address", 7, 2, 1, 0);
    CHECK(address->references == 1);
    festrt_thing_set_thing(user, "address", 7, address, 0);
    festrt_thing_clear(&user);
    CHECK(address->references == 1 && address->count == 2);

    /* Groups of groups copy all the way down. */
    FestGroup outer = {NULL, 0, 0, 0, 0}, twin = {NULL, 0, 0, 0, 0};
    festkit_json_to_group("[[1,2],[3]]", 11, &outer, 0);
    festrt_group_copy(&twin, &outer, 0);
    festrt_group_free(&outer);
    festrt_text_free(&text);
    festkit_json_from_group(&twin, &text);
    CHECK(text.length == 11 && memcmp(text.data, "[[1,2],[3]]", 11) == 0);
    festrt_group_clear(&twin);

    festrt_group_free(&whole);
    festrt_group_free(&parts);
    festrt_group_free(&tags);
    festrt_group_free(&copy);
    festrt_thing_free(&address);
    festrt_thing_free(&seen);
    festrt_text_free(&text);
}

/* Runs `attempt` in a process of its own, since a failure ends the
 * process, and checks it stopped with `message` in what it said. */
static void stops(void (*attempt)(const char *), const char *argument, const char *message)
{
    int ends[2];
    char said[600] = "";
    fflush(NULL);
    CHECK(pipe(ends) == 0);
    pid_t child = fork();
    if (child == 0) {
        dup2(ends[1], 2);
        close(ends[0]);
        close(ends[1]);
        attempt(argument);
        _exit(0); /* it should not have got this far */
    }
    close(ends[1]);
    size_t length = 0;
    ssize_t got;
    while (length + 1 < sizeof said &&
           (got = read(ends[0], said + length, sizeof said - 1 - length)) > 0) {
        length += (size_t)got;
    }
    said[length] = '\0';
    close(ends[0]);
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 1);
    CHECK(strstr(said, message) != NULL);
    if (strstr(said, message) == NULL) {
        fprintf(stderr, "    wanted: %s\n    said: %s\n", message, said);
    }
    if (strstr(message, "nested too deeply.") != NULL && strstr(message, "JSON") == NULL) {
        return; /* running out of depth always stops the program */
    }
    /* The same inside an attempt: the failure is kept with that message,
     * the function comes back, and nothing it made is left behind. */
    FestText kept = {NULL, 0, 0};
    int64_t line = -1;
    festrt_catch(NULL, true);
    attempt(argument);
    festrt_catch(NULL, false);
    CHECK(festrt_failing());
    CHECK(festrt_take_failure(&kept, &line) && !festrt_failing());
    festrt_append_text(&kept, "", 1);
    CHECK(kept.data != NULL && strstr(kept.data, message) != NULL);
    CHECK(line == 0);
    festrt_text_free(&kept);
}

static void into_thing(const char *json)
{
    FestThing *thing = NULL;
    festkit_json_to_thing(json, strlen(json), &thing, 0);
}

static void into_any_group(const char *json)
{
    FestGroup group = {NULL, 0, 0, 0, 0};
    festkit_json_to_group(json, strlen(json), &group, 0);
}

static void into_integers(const char *json)
{
    FestGroup group = {NULL, 0, 0, 2, 0};
    festkit_json_to_group(json, strlen(json), &group, 0);
}

static void into_decimals(const char *json)
{
    FestGroup group = {NULL, 0, 0, 3, 0};
    festkit_json_to_group(json, strlen(json), &group, 0);
}

/* What a thing read from `json` does when its property `a.b` is read. */
static void read_path(const char *json)
{
    FestThing *thing = NULL;
    FestText text = {NULL, 0, 0};
    festkit_json_to_thing(json, strlen(json), &thing, 0);
    festrt_thing_get_text(thing, "a.b", 3, &text, 0);
    festrt_text_free(&text);
    festrt_thing_free(&thing);
}

static void set_path(const char *json)
{
    FestThing *thing = NULL;
    festkit_json_to_thing(json, strlen(json), &thing, 0);
    festrt_thing_set_bits(thing, "a.b", 3, 2, 1, 0);
    festrt_thing_free(&thing);
}

/* A thing set where the way to it is missing: nothing takes it. */
static void set_thing_path(const char *json)
{
    FestThing *thing = NULL, *value = NULL;
    festkit_json_to_thing(json, strlen(json), &thing, 0);
    festrt_thing_assign(&value);
    festrt_thing_set_thing(thing, "a.b", 3, value, 0);
    festrt_thing_free(&value);
    festrt_thing_free(&thing);
}

static void as_thing(const char *json)
{
    FestThing *thing = NULL, *slot = NULL;
    festkit_json_to_thing(json, strlen(json), &thing, 0);
    festkit_json_get_thing(thing, "a", 1, &slot, 0);
    festrt_thing_free(&slot);
    festrt_thing_free(&thing);
}

static void as_text_group(const char *json)
{
    FestThing *thing = NULL;
    FestGroup group = {NULL, 0, 0, 1, 0};
    festkit_json_to_thing(json, strlen(json), &thing, 0);
    festkit_json_get_group(thing, "a", 1, &group, 0);
    festrt_group_free(&group);
    festrt_thing_free(&thing);
}

static void holds_itself(const char *how)
{
    FestThing *outer = NULL, *inner = NULL;
    FestGroup group = {NULL, 0, 0, 6, 0};
    festrt_thing_assign(&outer);
    festrt_thing_assign(&inner);
    festrt_thing_set_thing(outer, "in", 2, inner, 0);
    if (how[0] == 'd') {
        festrt_thing_set_thing(outer, "me", 2, outer, 0); /* directly */
    } else if (how[0] == 't') {
        festrt_thing_set_thing(inner, "up", 2, outer, 0); /* through a thing */
    } else if (how[0] == 'g') {
        festrt_group_add_thing(&group, outer);
        festrt_thing_set_group(inner, "all", 3, &group, 0); /* through a group */
    } else {
        festrt_thing_set_thing(outer, "in.me", 5, outer, 0); /* at the end of a path */
    }
    festrt_group_free(&group);
    festrt_thing_free(&inner);
    festrt_thing_free(&outer);
}

static void too_deep(const char *unused)
{
    (void)unused;
    FestThing *top = NULL, *next = NULL;
    FestText text = {NULL, 0, 0};
    festrt_thing_assign(&top);
    for (int i = 0; i < FESTRT_NESTING_MOST + 5; i++) {
        festrt_thing_assign(&next);
        festrt_thing_set_thing(next, "in", 2, top, 0);
        festrt_thing_free(&top);
        top = next;
        next = NULL;
    }
    festkit_json_from_thing(top, &text);
}

static void failures(void)
{
#define JSON "can't read this text as JSON: "
    stops(into_thing, "", JSON "a thing is read from an object, which starts with \"{\", at "
                          "character 1.");
    stops(into_thing, "  [1]", JSON "a thing is read from an object, which starts with \"{\", "
                               "at character 3.");
    stops(into_any_group, "{}", JSON "a group is read from a list, which starts with \"[\", "
                                "at character 1.");
    stops(into_thing, "{\"a\":1} x", JSON "something follows the value, at character 9.");
    stops(into_thing, "{\"a\":}", JSON "there is no value here, at character 6.");
    stops(into_thing, "{\"a\":", JSON "it ends where a value should be, at character 6.");
    stops(into_thing, "{a:1}", JSON "an object needs a name in double quotes here, at "
                               "character 2.");
    stops(into_thing, "{\"a\" 1}", JSON "a name needs \":\" after it, at character 6.");
    stops(into_thing, "{\"a\":1 \"b\":2}", JSON "an object needs \",\" or \"}\" here, at "
                                           "character 8.");
    stops(into_thing, "{\"a\":1,}", JSON "an object needs a name in double quotes here, at "
                                    "character 8.");
    stops(into_any_group, "[1 2]", JSON "a list needs \",\" or \"]\" here, at character 4.");
    stops(into_any_group, "[1,]", JSON "there is no value here, at character 4.");
    stops(into_thing, "{\"a\":\"x", JSON "a string is never closed, at character 8.");
    stops(into_thing, "{\"a\":\"x\ny\"}", JSON "a string holds a control character");
    stops(into_thing, "{\"a\":\"\\q\"}", JSON "a string has an escape JSON doesn't have, at "
                                         "character 8.");
    stops(into_thing, "{\"a\":\"\\u12\"}", JSON "a \\u escape needs four hex digits");
    stops(into_thing, "{\"a\":\"\\u1", JSON "a \\u escape is cut short");
    stops(into_thing, "{\"a\":\"\\ud800x\"}", JSON "a \\u escape is half of a pair with no "
                                              "second half");
    stops(into_thing, "{\"a\":\"\\ud800\\u0041\"}", JSON "a \\u escape is half of a pair "
                                                    "with no second half");
    stops(into_thing, "{\"a\":\"\\udc00\"}", JSON "a \\u escape is half of a pair with no "
                                             "first half");
    stops(into_thing, "{\"a\":01}", JSON "a number can't start with 0, at character 6.");
    stops(into_thing, "{\"a\":-}", JSON "a number needs a digit, at character 7.");
    stops(into_thing, "{\"a\":1.}", JSON "a number needs a digit after its point");
    stops(into_thing, "{\"a\":1e}", JSON "a number needs a digit in its exponent");
    stops(into_thing, "{\"a\":1e999}", JSON "a number is too large, at character 6.");
    stops(into_thing, "{\"a\":tru}", JSON "there is no value here, at character 6.");
    stops(into_thing, "{\"a\":[1,\"x\"]}", JSON "a list holds text among integers, and a "
                                           "group holds one type, at character 9.");
    stops(into_thing, "{\"a\":[1.5,true]}", JSON "a list holds true or false among decimals");
    stops(into_thing, "{\"a\":[{},[]]}", JSON "a list holds a list among things");
    stops(into_thing, "{\"a\":[1,null]}", JSON "a list holds null, and a group has no gaps, "
                                          "at character 9.");
    stops(into_integers, "[1,\"x\"]", JSON "a list holds text, but the group holds integers, "
                                      "at character 4.");
    stops(into_integers, "[1.5]", JSON "a list holds a number with a fraction, but the group "
                                  "holds integers");
    stops(into_decimals, "[1,{}]", JSON "a list holds an object, but the group holds decimals");
    char deep[512];
    size_t at = 0;
    for (int i = 0; i < 205; i++) {
        deep[at++] = '[';
    }
    deep[at] = '\0';
    stops(into_any_group, deep, JSON "it is nested too deeply, at character 202.");

    stops(read_path, "{\"a\":5}", "\"a\" holds no thing, so it has no \"b\".");
    stops(read_path, "{\"a\":{\"b\":{}}}",
          "\"a.b\" is a thing, so it can't be read as text or a number.");
    stops(read_path, "{\"a\":{\"b\":1,\"B\":2}}",
          "the thing has both \"b\" and \"B\", which differ only in case.");
    stops(read_path, "{\"A\":{},\"a\":{}}",
          "the thing has both \"A\" and \"a\", which differ only in case.");
    stops(set_path, "{}", "\"a.b\" can't be set: part of it is missing.");
    stops(set_path, "{\"a\":[]}", "\"a\" holds no thing, so it has no \"b\".");
    stops(set_thing_path, "{}", "\"a.b\" can't be set: part of it is missing.");
    stops(as_thing, "{\"a\":5}", "\"a\" is an integer, not a thing.");
    stops(as_thing, "{\"a\":\"[1]\"}", JSON "a thing is read from an object");
    stops(as_text_group, "{\"a\":{}}", "\"a\" is a thing, not a group.");
    stops(as_text_group, "{\"a\":[1]}", "\"a\" holds integers, but the group holds text.");
    stops(as_text_group, "{\"a\":\"[1]\"}", JSON "a list holds a whole number, but the group "
                                            "holds text");
    stops(holds_itself, "directly", "a thing can't hold itself.");
    stops(holds_itself, "thing", "a thing can't hold itself.");
    stops(holds_itself, "group", "a thing can't hold itself.");
    stops(holds_itself, "path", "a thing can't hold itself.");
    stops(too_deep, "", "things and groups are nested too deeply.");
#undef JSON
}

void test_json(void)
{
    failures();
    reading();
    nesting();
}
