/* libfestrt: formats, conversions and text (specification.md 3.4 and 3.7). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "festrt.h"

static const char *decimal(double value)
{
    static char buffer[40];
    size_t length = festrt_format_decimal(value, buffer);
    buffer[length < sizeof buffer ? length : 0] = '\0';
    return buffer;
}

static void printed_decimals(void)
{
    CHECK_STR(decimal(0.1), "0.1");
    CHECK_STR(decimal(3.5), "3.5");
    CHECK_STR(decimal(32.0), "32");
    CHECK_STR(decimal(0.0), "0");
    CHECK_STR(decimal(-0.0), "0");
    CHECK_STR(decimal(-2.25), "-2.25");
    CHECK_STR(decimal(1.0 / 3.0), "0.3333333333333333");
    CHECK_STR(decimal(0.1 + 0.2), "0.30000000000000004");
    CHECK_STR(decimal(100000.0), "100000");
    CHECK_STR(decimal(123456789012345680000.0), "123456789012345680000");
    CHECK_STR(decimal(1e21), "1e+21");
    CHECK_STR(decimal(1.5e25), "1.5e+25");
    CHECK_STR(decimal(-1.5e25), "-1.5e+25");
    CHECK_STR(decimal(0.000001), "0.000001");
    CHECK_STR(decimal(0.00000025), "2.5e-7");
    CHECK_STR(decimal(1e-7), "1e-7");
    CHECK_STR(decimal(0.05), "0.05");
    CHECK_STR(decimal(1234.5678), "1234.5678");
    CHECK_STR(decimal(9007199254740993.0), "9007199254740992");
    CHECK_STR(decimal(1.7976931348623157e308), "1.7976931348623157e+308");
    CHECK_STR(decimal(5e-324), "5e-324");
}

static int integer_is(const char *text, int64_t expected)
{
    int64_t value = 0;
    return festrt_parse_integer(text, strlen(text), &value) && value == expected;
}

static int not_integer(const char *text)
{
    int64_t value;
    return !festrt_parse_integer(text, strlen(text), &value);
}

static int decimal_is(const char *text, double expected)
{
    double value = 0;
    return festrt_parse_decimal(text, strlen(text), &value) && value == expected;
}

static int not_decimal(const char *text)
{
    double value;
    return !festrt_parse_decimal(text, strlen(text), &value);
}

static void parsing(void)
{
    CHECK(integer_is("32", 32));
    CHECK(integer_is("-4", -4));
    CHECK(integer_is("  42\t", 42));
    CHECK(integer_is("007", 7));
    CHECK(integer_is("9223372036854775807", INT64_MAX));
    CHECK(integer_is("-9223372036854775808", INT64_MIN));
    CHECK(not_integer("9223372036854775808"));
    CHECK(not_integer("3.5"));
    CHECK(not_integer("abc"));
    CHECK(not_integer(""));
    CHECK(not_integer("   "));
    CHECK(not_integer("-"));
    CHECK(not_integer("1 2"));
    CHECK(not_integer("+5"));
    CHECK(not_integer("12abc"));
    CHECK(not_integer("0x10"));

    CHECK(decimal_is("3.5", 3.5));
    CHECK(decimal_is("32", 32.0));
    CHECK(decimal_is(" -0.25 ", -0.25));
    CHECK(decimal_is("1.5e+25", 1.5e25));
    CHECK(decimal_is("2.5e-7", 2.5e-7));
    CHECK(decimal_is("1E3", 1000.0));
    CHECK(not_decimal("3."));
    CHECK(not_decimal(".5"));
    CHECK(not_decimal("abc"));
    CHECK(not_decimal(""));
    CHECK(not_decimal("1e"));
    CHECK(not_decimal("1e999")); /* not finite */
    CHECK(not_decimal("inf"));
    CHECK(not_decimal("nan"));
    CHECK(not_decimal("0x1p3"));
    CHECK(not_decimal("1.5 2"));

    bool value = false;
    CHECK(festrt_parse_boolean("true", 4, &value) && value);
    CHECK(festrt_parse_boolean("FALSE", 5, &value) && !value);
    CHECK(festrt_parse_boolean(" True ", 6, &value) && value);
    CHECK(!festrt_parse_boolean("yes", 3, &value));
    CHECK(!festrt_parse_boolean("1", 1, &value));
    CHECK(!festrt_parse_boolean("", 0, &value));
    CHECK(!festrt_parse_boolean("truer", 5, &value));

    /* Every printed decimal reads back as the same number. */
    static const double round_trip[] = {0.1, 1.0 / 3.0, 1.5e25, 2.5e-7, 5e-324, -123.456,
                                        1.7976931348623157e308, 4.35, 0.000001};
    for (size_t i = 0; i < sizeof round_trip / sizeof round_trip[0]; i++) {
        CHECK(decimal_is(decimal(round_trip[i]), round_trip[i]));
    }
}

static int text_is(const FestText *text, const char *expected)
{
    return text->length == strlen(expected) &&
           (text->length == 0 || memcmp(text->data, expected, text->length) == 0);
}

static void text_slots(void)
{
    FestText a = {NULL, 0, 0};
    FestText b = {NULL, 0, 0};
    CHECK(text_is(&a, ""));
    festrt_text_set(&a, "Hello", 5);
    CHECK(text_is(&a, "Hello"));
    festrt_text_set(&a, "Hi", 2);
    CHECK(text_is(&a, "Hi"));
    festrt_text_copy(&b, &a);
    festrt_text_set(&a, "changed", 7);
    CHECK(text_is(&b, "Hi"));

    /* A slot can be copied onto itself, and set from its own text. */
    festrt_text_copy(&a, &a);
    CHECK(text_is(&a, "changed"));
    festrt_text_set(&a, a.data + 2, 5);
    CHECK(text_is(&a, "anged"));

    festrt_text_set(&a, "", 0);
    festrt_append_text(&a, "n = ", 4);
    festrt_append_integer(&a, -42);
    festrt_append_text(&a, ", ", 2);
    festrt_append_decimal(&a, 2.5);
    festrt_append_text(&a, ", ", 2);
    festrt_append_boolean(&a, true);
    festrt_append_boolean(&a, false);
    CHECK(text_is(&a, "n = -42, 2.5, truefalse"));
    festrt_append_integer(&a, INT64_MIN);
    CHECK(text_is(&a, "n = -42, 2.5, truefalse-9223372036854775808"));

    festrt_text_move(&b, &a);
    CHECK(text_is(&b, "n = -42, 2.5, truefalse-9223372036854775808"));
    CHECK(a.data == NULL && a.length == 0 && a.capacity == 0);

    /* Text grows as needed. */
    for (int i = 0; i < 2000; i++) {
        festrt_append_text(&a, "0123456789", 10);
    }
    CHECK(a.length == 20000 && a.capacity >= 20000);
    CHECK(memcmp(a.data + 19990, "0123456789", 10) == 0);

    festrt_text_free(&a);
    CHECK(a.data == NULL && a.length == 0 && a.capacity == 0);
    festrt_text_free(&a);
    festrt_text_clear(&b);
    CHECK(b.data == NULL && b.length == 0 && b.capacity == 0);
    festrt_text_clear(&b);
}

static void comparing_text(void)
{
    CHECK(festrt_text_compare("Bob", 3, "Bob", 3) == 0);
    CHECK(festrt_text_compare("Bob", 3, "bob", 3) < 0); /* capitals come first */
    CHECK(festrt_text_compare("Bo", 2, "Bob", 3) < 0);  /* a shorter start comes first */
    CHECK(festrt_text_compare("Bob", 3, "Bo", 2) > 0);
    CHECK(festrt_text_compare("apple", 5, "banana", 6) < 0);
    CHECK(festrt_text_compare("", 0, "", 0) == 0);
    CHECK(festrt_text_compare(NULL, 0, "a", 1) < 0); /* a slot that holds no text yet */
    CHECK(festrt_text_compare("a", 1, NULL, 0) > 0);
    /* UTF-8 bytes compare in code point order: e-acute after z. */
    CHECK(festrt_text_compare("z", 1, "\xC3\xA9", 2) < 0);
    CHECK(festrt_text_compare("a\0b", 3, "a\0c", 3) < 0); /* bytes after a zero count */
}

static const char *resolved(const char *path, const char *home)
{
    static char result[256];
    const char *problem = NULL;
    char *made = festrt_resolve_path(path, strlen(path), home, &problem);
    snprintf(result, sizeof result, "%s", made != NULL ? made : problem);
    free(made);
    return result;
}

static void paths(void)
{
    CHECK_STR(resolved("notes.txt", "/home/ann"), "notes.txt");
    CHECK_STR(resolved("/var/log/app.log", "/home/ann"), "/var/log/app.log");
    CHECK_STR(resolved("~/reports/notes.txt", "/home/ann"), "/home/ann/reports/notes.txt");
    CHECK_STR(resolved("~\\reports\\notes.txt", "/home/ann"), "/home/ann/reports/notes.txt");
    CHECK_STR(resolved("..\\up\\notes.txt", NULL), "../up/notes.txt");
    /* Only `~/` at the start means home. */
    CHECK_STR(resolved("~notes", "/home/ann"), "~notes");
    CHECK_STR(resolved("a/~/b", "/home/ann"), "a/~/b");
    CHECK_STR(resolved("~", "/home/ann"), "~");
    CHECK_STR(resolved("~/x", NULL), "can't find the home folder.");
    CHECK_STR(resolved("~/x", ""), "can't find the home folder.");
    CHECK_STR(resolved("", "/home/ann"), "the path is empty.");
    const char *problem = NULL;
    CHECK(festrt_resolve_path("a\0b", 3, "/home/ann", &problem) == NULL);
    CHECK_STR(problem, "a path can't hold a zero byte.");
}

static const char *contents(const char *path)
{
    static FestText text;
    festrt_path_read(path, strlen(path), &text, 0);
    festrt_append_text(&text, "", 1); /* a terminator, for comparing */
    return text.data;
}

static void files(void)
{
    const char *path = "build/test_runtime_file.txt";
    size_t length = strlen(path);
    festrt_path_write(path, length, "one", 3, false, 0);
    CHECK_STR(contents(path), "one");
    festrt_path_write(path, length, "two", 3, true, 0);
    CHECK_STR(contents(path), "onetwo");
    festrt_path_write(path, length, "new", 3, false, 0); /* a write replaces everything */
    CHECK_STR(contents(path), "new");
    festrt_path_write(path, length, NULL, 0, false, 0);
    CHECK_STR(contents(path), "");

    /* A handle that is only written empties the file once, when it opens. */
    FestFile file = {NULL, 0, 0, 0};
    festrt_path_write(path, length, "old contents", 12, false, 0);
    festrt_file_assign(&file, FESTRT_FILE_WRITE);
    festrt_file_set_path(&file, path, length);
    CHECK_STR(contents(path), "old contents"); /* a path alone touches nothing */
    festrt_file_write(&file, "ab", 2, false, 0);
    festrt_file_write(&file, "cd", 2, false, 0);
    CHECK_STR(contents(path), "abcd");
    festrt_file_free(&file);
    CHECK(file.path == NULL && file.path_length == 0 && file.state == 0);

    /* A handle that is read keeps its place. */
    FestText text = {NULL, 0, 0};
    festrt_file_assign(&file, FESTRT_FILE_READ);
    festrt_file_set_path(&file, path, length);
    festrt_file_read(&file, &text, 0);
    CHECK(text.length == 4 && memcmp(text.data, "abcd", 4) == 0);
    festrt_file_read(&file, &text, 0);
    CHECK(text.length == 0);
    festrt_file_free(&file);

    /* Read and written: nothing is emptied, and writes follow the reads. */
    festrt_file_assign(&file, FESTRT_FILE_READ | FESTRT_FILE_WRITE);
    festrt_file_set_path(&file, path, length);
    festrt_file_read(&file, &text, 0);
    festrt_file_write(&file, "ef", 2, false, 0);
    festrt_file_clear(&file);
    CHECK_STR(contents(path), "abcdef");

    /* Only appended to: what is there stays. */
    festrt_file_assign(&file, FESTRT_FILE_APPEND);
    festrt_file_set_path(&file, path, length);
    festrt_file_write(&file, "gh", 2, true, 0);
    CHECK_STR(contents(path), "abcdefgh");

    /* A copy is a handle of its own, and a new path closes the old file. */
    FestFile copy = {NULL, 0, 0, 0};
    festrt_file_assign(&copy, FESTRT_FILE_READ);
    festrt_file_copy(&copy, &file);
    CHECK(copy.path != file.path && copy.path_length == length);
    festrt_file_read(&copy, &text, 0);
    CHECK(text.length == 8);
    festrt_file_set_path(&file, "build/test_runtime_other.txt", 28);
    festrt_file_write(&file, "x", 1, true, 0);
    CHECK_STR(contents(path), "abcdefgh");
    festrt_file_free(&file);
    festrt_file_free(&copy);
    festrt_file_free(&copy); /* freeing an empty handle does nothing */
    festrt_text_free(&text);

    /* A file with a zero byte and bytes that aren't UTF-8 comes back whole. */
    festrt_path_write(path, length, "a\0\xFF" "b", 4, false, 0);
    festrt_path_read(path, length, &text, 0);
    CHECK(text.length == 4 && memcmp(text.data, "a\0\xFF" "b", 4) == 0);
    /* A large file, read in more than one piece. */
    static char big[100000];
    memset(big, 'z', sizeof big);
    festrt_path_write(path, length, big, sizeof big, false, 0);
    festrt_path_read(path, length, &text, 0);
    CHECK(text.length == sizeof big && text.data[0] == 'z' && text.data[sizeof big - 1] == 'z');
    festrt_text_free(&text);
    remove(path);
    remove("build/test_runtime_other.txt");
}

void test_runtime(void)
{
    printed_decimals();
    parsing();
    text_slots();
    comparing_text();
    paths();
    files();
}
