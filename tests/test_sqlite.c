/* The sqlite kit (specification.md 3.18): connecting, queries and their
 * values, rows as things, and the failures that stop a program. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "check.h"
#include "festkit_json.h"
#include "festkit_sqlite.h"
#include "festrt.h"

#define DATABASE "build/test_sqlite.db"

static void sql(const char *text)
{
    festkit_sqlite_sql(text, strlen(text));
}

/* Runs one statement with no values. */
static void run(const char *text)
{
    festkit_sqlite_begin(false);
    sql(text);
    festkit_sqlite_run(NULL, NULL, 0);
}

/* Runs the query built so far and checks its rows, as JSON. */
static void rows_are(const char *expected)
{
    FestGroup rows = {NULL, 0, 0, 0, 0};
    FestText text = {NULL, 0, 0};
    festrt_group_assign(&rows, 6);
    festkit_sqlite_run(NULL, &rows, 0);
    festkit_json_from_group(&rows, &text);
    CHECK(text.length == strlen(expected) && memcmp(text.data, expected, text.length) == 0);
    if (text.length != strlen(expected) || memcmp(text.data, expected, text.length) != 0) {
        fprintf(stderr, "    got %.*s\n", (int)text.length, text.data);
    }
    festrt_text_free(&text);
    festrt_group_free(&rows);
}

static void query_is(const char *text, const char *expected)
{
    festkit_sqlite_begin(false);
    sql(text);
    rows_are(expected);
}

/* Runs `attempt` in a process of its own, since a failure ends the
 * process, and checks it stopped with exactly `message`. */
static void stops(void (*attempt)(const char *), const char *argument, const char *message)
{
    int ends[2];
    char said[1600] = "";
    char expected[1600];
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
    snprintf(expected, sizeof expected, "app.fest: %s\n", message);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 1);
    CHECK_STR(said, expected);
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
    CHECK_STR(kept.data != NULL ? kept.data : "", message);
    CHECK(line == 0);
    festrt_text_free(&kept);
}


static void connects(const char *path)
{
    festkit_sqlite_connect(path, strlen(path), 0);
}

static void runs(const char *text)
{
    connects(DATABASE);
    run(text);
}

static void runs_unconnected(const char *text)
{
    festkit_sqlite_disconnect();
    run(text);
}

static void reads(const char *text)
{
    FestGroup rows = {NULL, 0, 0, 6, 0};
    connects(DATABASE);
    festkit_sqlite_begin(false);
    sql(text);
    festkit_sqlite_run(NULL, &rows, 0);
    festrt_group_free(&rows);
}

/* A value where the SQL has no place for one, and a place with no value. */
static void binds_wrongly(const char *how)
{
    connects(DATABASE);
    festkit_sqlite_begin(false);
    if (how[0] == 'm') {
        sql("select '");
        festkit_sqlite_integer(1);
        sql("'");
    } else {
        sql("select ?");
    }
    festkit_sqlite_run(NULL, NULL, 0);
}

static void failures(void)
{
    stops(runs_unconnected, "select 1",
          "no database is connected: \"connect to sqlite\" comes before a query.");
    stops(connects, "build/no_such_folder/app.db",
          "can't open the SQLite database at build/no_such_folder/app.db: unable to open "
          "database file.");
    stops(connects, "", "the path is empty.");
    stops(connects, "scripts/test.sh",
          "can't open the SQLite database at scripts/test.sh: file is not a database.");
    stops(runs, "select * from userz", "query failed: no such table: userz.");
    stops(runs, "selec 1", "query failed: near \"selec\": syntax error.");
    stops(runs, "", "query failed: there is no SQL to run.");
    stops(runs, "  -- nothing but a comment", "query failed: there is no SQL to run.");
    stops(runs, "select 1; select 2",
          "query failed: a query runs one statement, and this SQL has more than one.");
    stops(runs, "select 1; selec",
          "query failed: a query runs one statement, and this SQL has more than one.");
    stops(runs, "insert into people (id, name) values (1, 'again')",
          "query failed: UNIQUE constraint failed: people.id.");
    stops(reads, "select x'00ff' as photo",
          "query failed: column \"photo\" holds bytes that are no text, which can't be read "
          "yet.");
    stops(binds_wrongly, "more values", "query failed: a value can only stand where SQL "
                                        "expects a value.");
    stops(binds_wrongly, "fewer", "query failed: a value can only stand where SQL expects a "
                                  "value.");
}

void test_sqlite(void)
{
    festrt_set_source("app.fest", true); /* whatever test ran before */
    remove(DATABASE);
    festkit_sqlite_disconnect(); /* with no connection, nothing happens */
    connects(DATABASE);
    run("create table people (id integer primary key, name text, score real, ok integer, "
        "note text)");
    CHECK(festrt_changed_rows(NULL) == 0);

    /* Values are bound, each as its own type, so none is read as SQL. */
    festkit_sqlite_begin(false);
    sql("insert into people (name, score, ok, note) values (");
    festkit_sqlite_text("x'); drop table people; --", 26);
    sql(", ");
    festkit_sqlite_decimal(2.5);
    sql(", ");
    festkit_sqlite_boolean(true);
    sql(", ");
    festkit_sqlite_text(NULL, 0); /* empty text is text, not null */
    sql("), (");
    festkit_sqlite_text("Zo\xc3\xab", 4);
    sql(", ");
    festkit_sqlite_integer(7);
    sql(", ");
    festkit_sqlite_boolean(false);
    sql(", null)");
    festkit_sqlite_run(NULL, NULL, 0);
    CHECK(festrt_changed_rows(NULL) == 2);

    /* A row is a thing: integers, decimals and text, and a null left out. */
    query_is("select * from people order by id",
             "[{\"id\":1,\"name\":\"x'); drop table people; --\",\"score\":2.5,\"ok\":1,"
             "\"note\":\"\"},{\"id\":2,\"name\":\"Zo\xc3\xab\",\"score\":7,\"ok\":0}]");
    CHECK(festrt_changed_rows(NULL) == 0); /* reading changes nothing */
    query_is("select 9223372036854775807 as most, -0.5 as part, 'a' || 'b' as joined",
             "[{\"most\":9223372036854775807,\"part\":-0.5,\"joined\":\"ab\"}]");
    query_is("select 1 as n, 2 as n, 3 as N", "[{\"n\":2,\"N\":3}]");
    query_is("select count(*), null as missing from people", "[{\"count(*)\":2}]");
    query_is("select name from people where id > 9", "[]");
    query_is("select 1 as n; -- a comment may follow", "[{\"n\":1}]");
    query_is("select 1 as n ;  ", "[{\"n\":1}]");

    /* The group is emptied before the rows go in. */
    FestGroup rows = {NULL, 0, 0, 0, 0};
    festrt_group_assign(&rows, 6);
    for (int i = 0; i < 2; i++) {
        festkit_sqlite_begin(false);
        sql("select id from people where id = ");
        festkit_sqlite_integer(2);
        festkit_sqlite_run(NULL, &rows, 0);
        CHECK(festrt_group_count(&rows) == 1);
    }
    festrt_group_free(&rows);

    /* A value where SQL takes a name only works pasted in. */
    festkit_sqlite_begin(true);
    sql("select ");
    festkit_sqlite_text("name", 4);
    sql(" from ");
    festkit_sqlite_text("people", 6);
    sql(" where id = ");
    festkit_sqlite_integer(2);
    sql(" and score > ");
    festkit_sqlite_decimal(1.5);
    sql(" and ok = ");
    festkit_sqlite_boolean(false);
    rows_are("[{\"name\":\"Zo\xc3\xab\"}]");

    run("update people set ok = 1 where id > 0");
    CHECK(festrt_changed_rows(NULL) == 2);
    run("delete from people where id = 2");
    CHECK(festrt_changed_rows(NULL) == 1);
    festkit_sqlite_begin(false);
    sql("insert into people (name) values ('New') returning id, name");
    rows_are("[{\"id\":2,\"name\":\"New\"}]");
    CHECK(festrt_changed_rows(NULL) == 1);

    /* A second connect closes the first, and the file keeps what was
     * written. */
    connects("build/test_sqlite_two.db");
    run("create table if not exists other (n integer)");
    connects(DATABASE);
    query_is("select count(*) as n from people", "[{\"n\":2}]");

    failures();
    festkit_sqlite_disconnect();
    festkit_sqlite_disconnect();
    remove(DATABASE);
    remove("build/test_sqlite_two.db");
}
