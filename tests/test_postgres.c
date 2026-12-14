/* The postgres kit (specification.md 3.18): its hashes against published
 * values, connection strings, and, where the tests have a server
 * (scripts/test.sh starts one), connecting and queries. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "check.h"
#include "festkit_json.h"
#include "festkit_postgres.h"
#include "festkit_tls.h"
#include "festrt.h"

static const char *hex_of(const uint8_t *bytes, size_t length)
{
    static char text[80];
    for (size_t i = 0; i < length && i < 32; i++) {
        snprintf(text + i * 2, 3, "%02x", bytes[i]);
    }
    return text;
}

static void md5_is(const char *text, const char *expected)
{
    char hex[33];
    festkit_postgres_md5(text, strlen(text), hex);
    CHECK_STR(hex, expected);
}

static void sha256_is(const char *text, const char *expected)
{
    uint8_t digest[32];
    festkit_postgres_sha256(text, strlen(text), digest);
    CHECK_STR(hex_of(digest, 32), expected);
}

static void hashes(void)
{
    char a[65];
    /* RFC 1321, and lengths on each side of a block's padding. */
    md5_is("", "d41d8cd98f00b204e9800998ecf8427e");
    md5_is("abc", "900150983cd24fb0d6963f7d28e17f72");
    md5_is("123456789012345678901234567890123456789012345678901234567890123456789"
           "0123456789"
           "0",
           "57edf4a22be3c955ac49da2e2107b67a");
    memset(a, 'a', 64);
    a[55] = '\0';
    md5_is(a, "ef1772b6dff9a122358552954ad0df65");
    sha256_is(a, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    a[55] = 'a';
    a[56] = '\0';
    md5_is(a, "3b0c8ac703f828b04c6c197006d17218");
    sha256_is(a, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    a[56] = 'a';
    a[64] = '\0';
    md5_is(a, "014842d480b571495a4a0363793f7367");
    sha256_is(a, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
    /* FIPS 180-4. */
    sha256_is("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    sha256_is("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    sha256_is("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    /* RFC 4231: a short key, and one longer than a block. */
    uint8_t digest[32], key[131];
    festkit_postgres_hmac("Jefe", 4, "what do ya want for nothing?", 28, digest);
    CHECK_STR(hex_of(digest, 32),
              "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    memset(key, 0xaa, sizeof key);
    festkit_postgres_hmac(key, sizeof key, "Test Using Larger Than Block-Size Key - Hash Key First",
                          54, digest);
    CHECK_STR(hex_of(digest, 32),
              "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
    /* PBKDF2 with HMAC-SHA-256, as RFC 7914 gives it. */
    festkit_postgres_salted("password", (const uint8_t *)"salt", 4, 1, digest);
    CHECK_STR(hex_of(digest, 32),
              "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    festkit_postgres_salted("password", (const uint8_t *)"salt", 4, 2, digest);
    CHECK_STR(hex_of(digest, 32),
              "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
    festkit_postgres_salted("password", (const uint8_t *)"salt", 4, 4096, digest);
    CHECK_STR(hex_of(digest, 32),
              "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");

    /* SCRAM-SHA-256: the exchange RFC 7677 shows. */
    char final[400];
    const char *first = "n=user,r=rOprNGfwEbeRWgbNEkqO";
    const char *server = "r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0,"
                         "s=W22ZaJ0SNY7soEsUEjb6gQ==,i=4096";
    CHECK(festkit_postgres_scram("pencil", first, server, final, sizeof final, digest));
    CHECK_STR(final, "c=biws,r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0,"
                     "p=dHzbZapWIk4jUhN+Ute9ytag9zjfMHgsqmmiz7AndVQ=");
    /* What the server must answer with:
     * v=6rriTRBi23WpRR/wtup+mMhUZUn/dB5nLTJRsjl95G4= */
    CHECK_STR(hex_of(digest, 32),
              "eabae24d1062db75a9451ff0b6ea7e98c8546549ff741e672d3251b2397de46e");
    /* A server that doesn't carry on from the client's nonce, or sends
     * what is no SCRAM message. */
    CHECK(!festkit_postgres_scram("pencil", first, "r=other,s=W22ZaJ0SNY7soEsUEjb6gQ==,i=4096",
                                  final, sizeof final, digest));
    CHECK(!festkit_postgres_scram("pencil", first,
                                  "r=rOprNGfwEbeRWgbNEkqO,s=W22ZaJ0SNY7soEsUEjb6gQ==,i=4096", final,
                                  sizeof final, digest));
    CHECK(!festkit_postgres_scram("pencil", first, "r=rOprNGfwEbeRWgbNEkqOx,s=!!!,i=4096", final,
                                  sizeof final, digest));
    CHECK(!festkit_postgres_scram("pencil", first,
                                  "r=rOprNGfwEbeRWgbNEkqOx,s=W22ZaJ0SNY7soEsUEjb6gQ==,i=0", final,
                                  sizeof final, digest));
    CHECK(!festkit_postgres_scram("pencil", first,
                                  "r=rOprNGfwEbeRWgbNEkqOx,s=W22ZaJ0SNY7soEsUEjb6gQ==", final,
                                  sizeof final, digest));
    CHECK(!festkit_postgres_scram("pencil", first, "e=other-error", final, sizeof final, digest));
    CHECK(!festkit_postgres_scram("pencil", first,
                                  "r=rOprNGfwEbeRWgbNEkqOx,s=W22ZaJ0SNY7soEsUEjb6gQ==,i=4096",
                                  final, 40, digest));

    /* Where SQL so far ends inside text, a quoted name or a comment. */
    static const struct {
        const char *sql;
        bool open;
    } ends[] = {
        {"", false},
        {"select 1 where a = ", false},
        {"select 'it''s' || ", false},
        {"select '", true},
        {"select 'it''s ", true},
        {"select \"a\"\"b\", ", false},
        {"select \"a\"\"b", true},
        {"select 'a\\' || ", false},     /* a backslash is itself, */
        {"select E'a\\' || ", true},     /* except in text marked E */
        {"select e'a\\'' || ", false},
        {"select name'a\\' || ", false}, /* a name that ends in e marks nothing */
        {"select 1 -- note ", true},
        {"select 1 -- note\n + ", false},
        {"select 1 - - ", false},
        {"select 1 /* note ", true},
        {"select 1 /* a /* b */ ", true},
        {"select 1 /* a /* b */ c */ + ", false},
        {"select 1 / 2 * ", false},
        {"select $$it's ", true},
        {"select $$it's$$ || ", false},
        {"select $tag$ a $$ b $other$ ", true},
        {"select $tag$ a $$ b $tag$ || ", false},
        {"select $1 + $2 + ", false},
        {"select a$b$c, '", true},
        {"select a$b$ || ", false},
        {"select '--' || ", false},
        {"select '/*' || ", false},
        {"select \"'\" || ", false},
        {"select /* ' */ ", false},
        {"select -- '\n ", false},
        {"select $", false},
        {"select '$$' || ", false},
    };
    for (size_t i = 0; i < sizeof ends / sizeof ends[0]; i++) {
        if (festkit_postgres_open(ends[i].sql, strlen(ends[i].sql)) != ends[i].open) {
            fprintf(stderr, "    %s\n", ends[i].sql);
        }
        CHECK(festkit_postgres_open(ends[i].sql, strlen(ends[i].sql)) == ends[i].open);
    }

    CHECK(festkit_postgres_changed("INSERT 0 3") == 3);
    CHECK(festkit_postgres_changed("UPDATE 12") == 12);
    CHECK(festkit_postgres_changed("DELETE 0") == 0);
    CHECK(festkit_postgres_changed("MERGE 2") == 2);
    CHECK(festkit_postgres_changed("SELECT 5") == 0);
    CHECK(festkit_postgres_changed("CREATE TABLE") == 0);
    CHECK(festkit_postgres_changed("") == 0);
}

/* Reads a connection string and checks where it leads; `password` and
 * `sslmode` may be NULL. */
static void leads(const char *string, const char *host, const char *port, const char *user,
                  const char *password, const char *database, const char *sslmode, bool local)
{
    FestPostgresTarget target;
    const char *problem = NULL;
    CHECK(festkit_postgres_parse(string, strlen(string), &target, &problem));
    if (target.host == NULL) {
        fprintf(stderr, "    %s: %s\n", string, problem != NULL ? problem : "");
        return;
    }
    CHECK_STR(target.host, host);
    CHECK_STR(target.port, port);
    CHECK_STR(target.user, user);
    CHECK_STR(target.database, database);
    CHECK((target.password == NULL) == (password == NULL));
    CHECK_STR(target.password != NULL ? target.password : "", password != NULL ? password : "");
    CHECK_STR(target.sslmode != NULL ? target.sslmode : "", sslmode != NULL ? sslmode : "");
    CHECK(festkit_postgres_local(&target) == local);
    CHECK(target.socket == (host[0] == '/'));
    festkit_postgres_target_free(&target);
}

static void no_string(const char *string, const char *expected)
{
    FestPostgresTarget target;
    const char *problem = NULL;
    CHECK(!festkit_postgres_parse(string, strlen(string), &target, &problem));
    CHECK_STR(problem != NULL ? problem : "", expected);
    CHECK(target.host == NULL && target.user == NULL);
}

static void strings(void)
{
    setenv("USER", "me", 1);
    leads("postgres://ann:pw@db.example.com:6543/shop?sslmode=require", "db.example.com", "6543",
          "ann", "pw", "shop", "require", false);
    leads("postgresql://localhost/app", "localhost", "5432", "me", NULL, "app", NULL, true);
    leads("  postgres://127.0.0.1  ", "127.0.0.1", "5432", "me", NULL, "me", NULL, true);
    leads("postgres://ann@[::1]:5433/app", "::1", "5433", "ann", NULL, "app", NULL, true);
    leads("postgres://[2001:db8::7]/app", "2001:db8::7", "5432", "me", NULL, "app", NULL, false);
    /* Escapes, a password with an @ and a colon in it, and an empty one. */
    leads("postgres://a%20b:p%40ss%3Aw@host/my%2Fdb", "host", "5432", "a b", "p@ss:w", "my/db",
          NULL, false);
    leads("postgres://ann:p@ss@host/app", "host", "5432", "ann", "p@ss", "app", NULL, false);
    leads("postgres://ann:@host", "host", "5432", "ann", "", "ann", NULL, false);
    /* With no host, the local socket; a host that is a folder is one too. */
    leads("postgres:///app", "/var/run/postgresql", "5432", "me", NULL, "app", NULL, true);
    leads("postgres://%2Ftmp%2Fpg/app?application_name=x&sslmode=disable", "/tmp/pg", "5432", "me",
          NULL, "app", "disable", true);
    leads("postgres://host?dbname=other&user=bob&port=7&password=x&host=elsewhere", "elsewhere",
          "7", "bob", "x", "other", NULL, false);
    /* The form in words. */
    leads("host=localhost port=5433 user=ann password=pw dbname=app sslmode=prefer", "localhost",
          "5433", "ann", "pw", "app", "prefer", true);
    leads("dbname=app", "/var/run/postgresql", "5432", "me", NULL, "app", NULL, true);
    leads("host = db.example.com  user='a b'  password='it\\'s \\\\ here'", "db.example.com",
          "5432", "a b", "it's \\ here", "a b", NULL, false);
    leads("host=/tmp/pg dbname=x\\ y connect_timeout=5", "/tmp/pg", "5432", "me", NULL, "x y", NULL,
          true);
    unsetenv("USER");
    leads("host=localhost", "localhost", "5432", "postgres", NULL, "postgres", NULL, true);

    no_string("", "the connection string is empty");
    no_string("   ", "the connection string is empty");
    no_string("localhost", "the connection string is neither a postgres:// address nor words "
                           "such as host=localhost dbname=app");
    no_string("mysql://localhost/app", "the connection string is neither a postgres:// address "
                                       "nor words such as host=localhost dbname=app");
    no_string("host=x colour=blue", "the connection string has a word Festina doesn't know");
    no_string("host=x =y", "the connection string is neither a postgres:// address nor words "
                           "such as host=localhost dbname=app");
    no_string("password='never closed", "the connection string has a quote that is never closed");
    no_string("postgres://host:port/app",
              "the connection string's port is no number from 1 to 65535");
    no_string("postgres://host:0/app", "the connection string's port is no number from 1 to 65535");
    no_string("host=x port=70000", "the connection string's port is no number from 1 to 65535");
    no_string("host=x port=", "the connection string's port is no number from 1 to 65535");
    no_string("postgres://[::1/app",
              "the connection string has an address that is never closed with ]");
    no_string("postgres://a%2:b@host", "the connection string has a broken % escape");
    no_string("postgres://a:%zz@host", "the connection string has a broken % escape");
    no_string("postgres://ho%00st", "the connection string has a broken % escape");
    no_string("postgres://host/a%", "the connection string has a broken % escape");
    no_string("postgres://host/app?sslmode", "the connection string has a setting with no =");
    no_string("postgres://host/app?sslmode=%4", "the connection string has a broken % escape");
    no_string("postgres://host/app?colour=blue",
              "the connection string has a word Festina doesn't know");
}

/* ---- With a server ---- */

static const char *server = NULL; /* FESTINA_TEST_POSTGRES */

static void connects(const char *string)
{
    festkit_postgres_connect(string, strlen(string), 10, 0);
}

static void sql(const char *text)
{
    festrt_query_sql(text, strlen(text));
}

static void run(const char *text)
{
    festrt_query_begin(false);
    sql(text);
    festrt_query_run(NULL, NULL, 0);
}

static void rows_are(const char *expected)
{
    FestGroup rows = {NULL, 0, 0, 0, 0};
    FestText text = {NULL, 0, 0};
    festrt_group_assign(&rows, 6);
    festrt_query_run(NULL, &rows, 0);
    festkit_json_from_group(&rows, &text);
    festrt_append_text(&text, "", 1);
    CHECK_STR(text.data != NULL ? text.data : "", expected);
    festrt_text_free(&text);
    festrt_group_free(&rows);
}

static void query_is(const char *text, const char *expected)
{
    festrt_query_begin(false);
    sql(text);
    rows_are(expected);
}

/* Runs `attempt` in a process of its own, which must stop with `message`,
 * and again inside an attempt, which must come back with it. */
static void stops(void (*attempt)(const char *), const char *argument, const char *message)
{
    int ends[2];
    char said[1600] = "", expected[1600];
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

    FestText kept = {NULL, 0, 0};
    int64_t line = -1;
    festrt_catch(NULL, true);
    attempt(argument);
    festrt_catch(NULL, false);
    CHECK(festrt_take_failure(&kept, &line) && !festrt_failing());
    festrt_append_text(&kept, "", 1);
    CHECK_STR(kept.data != NULL ? kept.data : "", message);
    festrt_text_free(&kept);
}

static void runs(const char *text)
{
    connects(server);
    run(text);
}

static void pools(const char *size)
{
    festkit_postgres_connect(server, strlen(server), atoi(size), 0);
}

/* The server's own address with other words put in place of some. */
static void connects_as(const char *words)
{
    char string[600];
    const char *at = strrchr(server, '@');
    const char *port = at != NULL ? strrchr(at, ':') : NULL;
    snprintf(string, sizeof string, words, port != NULL ? atoi(port + 1) : 0);
    connects(string);
}

static void binds_wrongly(const char *unused)
{
    (void)unused;
    connects(server);
    festrt_query_begin(false);
    sql("select 1 where ");
    festrt_query_integer(1);
    sql(" = 1 and 'x' = 'x");
    festrt_query_integer(2); /* inside the text, where the server would see no value */
    sql("'");
    festrt_query_run(NULL, NULL, 0);
}

static void binds_untyped(const char *unused)
{
    (void)unused;
    connects(server);
    festrt_query_begin(false);
    sql("select ");
    festrt_query_text("a", 1); /* text takes the type the SQL needs, and this needs none */
    sql(" is null");
    festrt_query_run(NULL, NULL, 0);
}

/* ---- Encryption (specification.md 3.18) ---- */

/* What a connection string asks for, by where its server is and whether
 * the program may go without encryption elsewhere. */
static void asks(const char *string, bool open, int wanted, int check, const char *roots)
{
    FestPostgresTarget target;
    FestPostgresEncryption encryption;
    const char *problem = NULL;
    CHECK(festkit_postgres_parse(string, strlen(string), &target, &problem));
    if (target.host == NULL) {
        return;
    }
    CHECK(festkit_postgres_encryption(&target, open, &encryption, &problem));
    if (encryption.wanted != wanted || encryption.check != check) {
        fprintf(stderr, "    %s: wanted %d, check %d\n", string, encryption.wanted,
                encryption.check);
    }
    CHECK(encryption.wanted == wanted && encryption.check == check);
    CHECK((encryption.roots == NULL) == (roots == NULL));
    CHECK_STR(encryption.roots != NULL ? encryption.roots : "", roots != NULL ? roots : "");
    festkit_postgres_target_free(&target);
}

static void modes(void)
{
    enum { NEVER, OFFERED, ALWAYS };
    setenv("USER", "me", 1);
    /* With nothing said: a server on this machine encrypts when it offers
     * to, unchecked; one elsewhere must, and is checked in full, unless
     * the program may go without, and even then is checked when it does. */
    asks("postgres://localhost/app", false, OFFERED, FESTRT_TLS_UNCHECKED, NULL);
    asks("postgres://127.0.0.1/app", true, OFFERED, FESTRT_TLS_UNCHECKED, NULL);
    asks("postgres://[::1]/app", false, OFFERED, FESTRT_TLS_UNCHECKED, NULL);
    asks("postgres://db.example.com/app", false, ALWAYS, FESTRT_TLS_HOST, NULL);
    asks("postgres://db.example.com/app", true, OFFERED, FESTRT_TLS_HOST, NULL);
    /* Authorities named: checked in full, wherever the server is. */
    asks("postgres://localhost/app?sslrootcert=/ca.pem", false, ALWAYS, FESTRT_TLS_HOST,
         "/ca.pem");
    asks("postgres://db.example.com/app?sslrootcert=/ca.pem", false, ALWAYS, FESTRT_TLS_HOST,
         "/ca.pem");
    asks("host=db.example.com sslrootcert=/ca.pem", true, OFFERED, FESTRT_TLS_HOST, "/ca.pem");
    asks("postgres://localhost/app?sslrootcert=system", false, ALWAYS, FESTRT_TLS_HOST, NULL);
    asks("postgres://db.example.com/app?sslrootcert=system", true, ALWAYS, FESTRT_TLS_HOST, NULL);
    asks("postgres://db.example.com/app?sslrootcert=system&sslmode=verify-full", true, ALWAYS,
         FESTRT_TLS_HOST, NULL);
    /* The modes, as PostgreSQL's own client reads them. */
    static const char *const hosts[] = {"localhost", "db.example.com"};
    for (size_t i = 0; i < 2; i++) {
        for (int open = 0; open < 2; open++) {
            char string[200];
#define ASKS(words, wanted, check, roots)                                                \
    snprintf(string, sizeof string, "host=%s " words, hosts[i]);                         \
    asks(string, open != 0, wanted, check, roots)
            ASKS("sslmode=disable", NEVER, FESTRT_TLS_UNCHECKED, NULL);
            ASKS("sslmode=allow", OFFERED, FESTRT_TLS_UNCHECKED, NULL);
            ASKS("sslmode=prefer", OFFERED, FESTRT_TLS_UNCHECKED, NULL);
            ASKS("sslmode=prefer sslrootcert=/ca.pem", OFFERED, FESTRT_TLS_UNCHECKED, "/ca.pem");
            ASKS("sslmode=require", ALWAYS, FESTRT_TLS_UNCHECKED, NULL);
            ASKS("sslmode=require sslrootcert=/ca.pem", ALWAYS, FESTRT_TLS_AUTHORITY, "/ca.pem");
            ASKS("sslmode=verify-ca", ALWAYS, FESTRT_TLS_AUTHORITY, NULL);
            ASKS("sslmode=verify-ca sslrootcert=/ca.pem", ALWAYS, FESTRT_TLS_AUTHORITY,
                 "/ca.pem");
            ASKS("sslmode=verify-full", ALWAYS, FESTRT_TLS_HOST, NULL);
            ASKS("sslmode=verify-full sslrootcert=/ca.pem", ALWAYS, FESTRT_TLS_HOST, "/ca.pem");
#undef ASKS
        }
    }
    /* A local socket has no encryption, whatever the string says. */
    asks("host=/tmp sslmode=verify-full sslrootcert=/ca.pem", false, NEVER, FESTRT_TLS_UNCHECKED,
         "/ca.pem");
    asks("postgres:///app", false, NEVER, FESTRT_TLS_UNCHECKED, NULL);
}

/* A server of the test's own that is asked for encryption and answers
 * with one byte, `answer`, then reads until the client goes. It takes
 * connections until it is stopped. */
static pid_t pretender = -1;
static int pretender_port = 0;

static void pretend(char answer)
{
    struct sockaddr_in address;
    socklen_t length = sizeof address;
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&address, sizeof address) == 0 &&
          listen(listener, 8) == 0 &&
          getsockname(listener, (struct sockaddr *)&address, &length) == 0);
    pretender_port = ntohs(address.sin_port);
    fflush(NULL);
    pretender = fork();
    if (pretender == 0) {
        for (;;) {
            char bytes[64];
            int client = accept(listener, NULL, NULL);
            if (client < 0) {
                _exit(1);
            }
            if (recv(client, bytes, 8, MSG_WAITALL) == 8) {
                (void)send(client, &answer, 1, MSG_NOSIGNAL);
                (void)recv(client, bytes, sizeof bytes, 0);
            }
            close(client);
        }
    }
    close(listener);
}

static void pretend_no_more(void)
{
    int status = 0;
    kill(pretender, SIGKILL);
    waitpid(pretender, &status, 0);
}

/* Connects to the pretender as `words` say, with %d for its port. */
static void connects_pretender(const char *words)
{
    char string[400];
    snprintf(string, sizeof string, words, pretender_port);
    connects(string);
}

/* A server that offers no encryption, and one that is no PostgreSQL. */
static void unoffered(void)
{
    char program[] = "app", flag[] = "--allow-unencrypted-postgres";
    char *with[] = {program, flag, NULL};
    festkit_tls_use();
    pretend('N');
    /* On this machine the connection goes on in the clear, which this
     * server then ends; asked for, encryption is not done without. */
    stops(connects_pretender, "postgres://u:p@127.0.0.1:%d/app",
          "can't connect to PostgreSQL at 127.0.0.1: the server closed the connection.");
    stops(connects_pretender, "postgres://u:p@127.0.0.1:%d/app?sslmode=prefer",
          "can't connect to PostgreSQL at 127.0.0.1: the server closed the connection.");
    stops(connects_pretender, "postgres://u:p@127.0.0.1:%d/app?sslmode=require",
          "can't connect to PostgreSQL at 127.0.0.1: the server doesn't offer an encrypted "
          "connection, which sslmode=require asks for.");
    stops(connects_pretender, "postgres://u:p@127.0.0.1:%d/app?sslmode=verify-full",
          "can't connect to PostgreSQL at 127.0.0.1: the server doesn't offer an encrypted "
          "connection, which sslmode=verify-full asks for.");
    stops(connects_pretender, "postgres://u:p@127.0.0.1:%d/app?sslrootcert=/ca.pem",
          "can't connect to PostgreSQL at 127.0.0.1: the server doesn't offer an encrypted "
          "connection, which sslrootcert asks for.");
    /* Elsewhere, only a program started to allow it goes on. */
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app",
          "0.0.0.0 does not offer an encrypted connection; run with "
          "--allow-unencrypted-postgres to connect without one.");
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app?sslmode=prefer",
          "0.0.0.0 does not offer an encrypted connection; run with "
          "--allow-unencrypted-postgres to connect without one.");
    festrt_set_arguments(2, with);
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app",
          "can't connect to PostgreSQL at 0.0.0.0: the server closed the connection.");
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app?sslmode=allow",
          "can't connect to PostgreSQL at 0.0.0.0: the server closed the connection.");
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app?sslmode=require",
          "can't connect to PostgreSQL at 0.0.0.0: the server doesn't offer an encrypted "
          "connection, which sslmode=require asks for.");
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app?sslrootcert=system",
          "can't connect to PostgreSQL at 0.0.0.0: the server doesn't offer an encrypted "
          "connection, which sslrootcert asks for.");
    festrt_set_arguments(0, NULL);
    /* A program built without the tls kit says so where encryption is
     * needed. */
    festrt_tls_set(NULL);
    stops(connects_pretender, "postgres://u:p@127.0.0.1:%d/app?sslmode=require",
          "this needs the tls kit, which this program was built without.");
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app",
          "this needs the tls kit, which this program was built without.");
    stops(connects_pretender, "postgres://u:p@0.0.0.0:%d/app?sslmode=prefer",
          "this needs the tls kit, which this program was built without.");
    festkit_tls_use();
    pretend_no_more();

    pretend('E'); /* what a server from before encryption answers with */
    stops(connects_pretender, "postgres://u:p@127.0.0.1:%d/app",
          "can't connect to PostgreSQL at 127.0.0.1: the server answered with what is no "
          "PostgreSQL.");
    pretend_no_more();
    pretend('S'); /* says yes, and then speaks no TLS */
    {
        FestText kept = {NULL, 0, 0};
        int64_t line = -1;
        festrt_catch(NULL, true);
        connects_pretender("postgres://u:p@127.0.0.1:%d/app");
        festrt_catch(NULL, false);
        CHECK(festrt_take_failure(&kept, &line));
        festrt_append_text(&kept, "", 1);
        static const char start[] = "can't connect to PostgreSQL at 127.0.0.1: the encrypted "
                                    "connection couldn't be set up (";
        CHECK(kept.data != NULL && strncmp(kept.data, start, sizeof start - 1) == 0);
        festrt_text_free(&kept);
    }
    pretend_no_more();
}

/* The tests' server, with words after its address; {certs} stands for the
 * folder of the tests' certificates and {host} for the host. */
static const char *host_now = "127.0.0.1";

static void connects_with(const char *words)
{
    char string[1200], filled[1200];
    const char *at = strrchr(server, '@');
    const char *port = at != NULL ? strrchr(at, ':') : NULL;
    const char *certs = getenv("FESTINA_TEST_CERTS");
    snprintf(string, sizeof string, "postgres://festina:secret@%s:%d/postgres%s", host_now,
             port != NULL ? atoi(port + 1) : 0, words);
    const char *mark = strstr(string, "{certs}");
    if (mark != NULL) {
        snprintf(filled, sizeof filled, "%.*s%s%s", (int)(mark - string), string,
                 certs != NULL ? certs : "", mark + 7);
        connects(filled);
    } else {
        connects(string);
    }
}

static void is_encrypted(bool expected)
{
    query_is("select ssl from pg_stat_ssl where pid = pg_backend_pid()",
             expected ? "[{\"ssl\":true}]" : "[{\"ssl\":false}]");
}

static void encrypts(void)
{
    static const char *const untrusted =
        "can't connect to PostgreSQL at 127.0.0.1: its certificate isn't signed by an "
        "authority this machine trusts.";
    char program[] = "app", flag[] = "--allow-unencrypted-postgres";
    char *with[] = {program, flag, NULL};
    char expected[900];
    const char *certs = getenv("FESTINA_TEST_CERTS");
    bool trusts = festkit_tls_system_roots() != NULL;
    if (certs == NULL) {
        return;
    }
    /* The tests' server offers encryption, so a connection takes it
     * unless told not to; what was sent and read above went encrypted. */
    host_now = "127.0.0.1";
    connects(server);
    is_encrypted(true);
    connects_with("?sslmode=disable");
    is_encrypted(false);
    connects_with("?sslmode=allow");
    is_encrypted(true);
    connects_with("?sslmode=prefer");
    is_encrypted(true);
    connects_with("?sslmode=require");
    is_encrypted(true);
    /* Checked against the tests' authority, by address and by name. */
    connects_with("?sslrootcert={certs}/ca.pem");
    is_encrypted(true);
    connects_with("?sslmode=verify-full&sslrootcert={certs}/ca.pem");
    is_encrypted(true);
    connects_with("?sslmode=verify-ca&sslrootcert={certs}/ca.pem");
    is_encrypted(true);
    connects_with("?sslmode=require&sslrootcert={certs}/ca.pem");
    is_encrypted(true);
    host_now = "localhost";
    connects_with("?sslmode=verify-full&sslrootcert={certs}/ca.pem");
    is_encrypted(true);
    host_now = "127.0.0.1";
    /* Everything still works encrypted and checked: values, rows, failures. */
    run("create temporary table festina_sealed (n bigint, t text)");
    festrt_query_begin(false);
    sql("insert into festina_sealed select n, repeat(");
    festrt_query_text("x", 1);
    sql(", 2000) from generate_series(1, 3000) as n");
    festrt_query_run(NULL, NULL, 0);
    CHECK(festrt_changed_rows(NULL) == 3000);
    query_is("select count(*) as rows, sum(length(t)) as letters from festina_sealed",
             "[{\"rows\":3000,\"letters\":6000000}]");
    {
        FestGroup rows = {NULL, 0, 0, 0, 0};
        festrt_group_assign(&rows, 6);
        festrt_query_begin(false);
        sql("select n, t from festina_sealed order by n");
        festrt_query_run(NULL, &rows, 0);
        CHECK(festrt_group_count(&rows) == 3000);
        festrt_group_free(&rows);
    }
    stops(connects_with, "?sslmode=verify-full&sslrootcert={certs}/ca.pem&dbname=none",
          "can't connect to PostgreSQL at 127.0.0.1: database \"none\" does not exist.");

    /* Certificates that are turned down. */
    if (trusts) {
        stops(connects_with, "?sslmode=verify-full", untrusted);
        stops(connects_with, "?sslmode=verify-ca", untrusted);
        stops(connects_with, "?sslrootcert=system", untrusted);
    }
    stops(connects_with, "?sslrootcert={certs}/other-ca.pem",
          "can't connect to PostgreSQL at 127.0.0.1: its certificate isn't signed by an "
          "authority in the sslrootcert file.");
    stops(connects_with, "?sslmode=require&sslrootcert={certs}/other-ca.pem",
          "can't connect to PostgreSQL at 127.0.0.1: its certificate isn't signed by an "
          "authority in the sslrootcert file.");
    snprintf(expected, sizeof expected,
             "can't connect to PostgreSQL at 127.0.0.1: can't read the certificates in "
             "%s/none.pem.",
             certs);
    stops(connects_with, "?sslrootcert={certs}/none.pem", expected);

    /* Reached by an address its certificate doesn't name: a server
     * elsewhere, which is checked in full without a word. */
    host_now = "0.0.0.0";
    if (trusts) {
        stops(connects_with, "",
              "can't connect to PostgreSQL at 0.0.0.0: its certificate isn't signed by an "
              "authority this machine trusts.");
    }
    stops(connects_with, "?sslrootcert={certs}/ca.pem",
          "can't connect to PostgreSQL at 0.0.0.0: its certificate is for another host.");
    stops(connects_with, "?sslmode=verify-full&sslrootcert={certs}/ca.pem",
          "can't connect to PostgreSQL at 0.0.0.0: its certificate is for another host.");
    stops(connects_with, "?sslmode=disable",
          "sslmode=disable leaves the connection to 0.0.0.0 unencrypted; run with "
          "--allow-unencrypted-postgres to allow that.");
    /* Encrypted, it needs no leave to be elsewhere. */
    connects_with("?sslmode=verify-ca&sslrootcert={certs}/ca.pem");
    is_encrypted(true);
    connects_with("?sslmode=require");
    is_encrypted(true);
    /* A program started to allow it goes without encryption when told
     * to, and is still checked when the server offers it. */
    festrt_set_arguments(2, with);
    connects_with("?sslmode=disable");
    is_encrypted(false);
    query_is("select 2 as n", "[{\"n\":2}]");
    stops(connects_with, "?sslrootcert={certs}/ca.pem",
          "can't connect to PostgreSQL at 0.0.0.0: its certificate is for another host.");
    festrt_set_arguments(0, NULL);
    host_now = "127.0.0.1";

    /* A local socket is never encrypted, and takes the words in silence. */
    const char *socket_string = getenv("FESTINA_TEST_POSTGRES_SOCKET");
    if (socket_string != NULL) {
        char string[900];
        snprintf(string, sizeof string, "%s sslmode=verify-full", socket_string);
        connects(string);
        is_encrypted(false);
    }

    /* Built without the tls kit, a program still reaches a server on this
     * machine, in the clear. */
    festrt_tls_set(NULL);
    connects(server);
    is_encrypted(false);
    stops(connects_with, "?sslmode=require",
          "this needs the tls kit, which this program was built without.");
    festkit_tls_use();
    connects(server);
    is_encrypted(true);
}

static void with_server(void)
{
    char message[600];
    const char *socket_string = getenv("FESTINA_TEST_POSTGRES_SOCKET");
    connects(server);
    run("drop table if exists festina_people");
    run("create table festina_people (id serial primary key, name text, score "
        "double precision, "
        "ok boolean, born date, small smallint, big bigint, exact numeric(10,2), "
        "doc jsonb)");
    CHECK(festrt_changed_rows(NULL) == 0);

    /* Values are sent beside the SQL, each as its own type. */
    festrt_query_begin(false);
    sql("insert into festina_people (name, score, ok, born, small, big, exact, "
        "doc) values (");
    festrt_query_text("x'); drop table festina_people; --", 34);
    sql(", ");
    festrt_query_decimal(2.5);
    sql(", ");
    festrt_query_boolean(true);
    sql(", ");
    festrt_query_text("2001-02-03", 10); /* text is read as the column's type */
    sql(", ");
    festrt_query_integer(-7);
    sql(", ");
    festrt_query_integer(INT64_MAX);
    sql(", ");
    festrt_query_decimal(12.25);
    sql(", ");
    festrt_query_text("{\"a\": [1, 2]}", 13);
    sql("), (");
    festrt_query_text("Zo\xc3\xab", 4);
    sql(", 7, false, null, null, null, null, null), (");
    festrt_query_text(NULL, 0);
    sql(", null, null, null, null, null, null, null)");
    festrt_query_run(NULL, NULL, 0);
    CHECK(festrt_changed_rows(NULL) == 3);

    /* Whole numbers come back as integers, other numbers as decimals,
     * true and false as booleans, the rest as text, and a null not at all. */
    query_is("select * from festina_people order by id",
             "[{\"id\":1,\"name\":\"x'); drop table festina_people; "
             "--\",\"score\":2.5,"
             "\"ok\":true,\"born\":\"2001-02-03\",\"small\":-7,\"big\":"
             "9223372036854775807,"
             "\"exact\":12.25,\"doc\":\"{\\\"a\\\": [1, 2]}\"},"
             "{\"id\":2,\"name\":\"Zo\xc3\xab\",\"score\":7,\"ok\":false},"
             "{\"id\":3,\"name\":\"\"}]");
    CHECK(festrt_changed_rows(NULL) == 0);
    query_is("select count(*) as total, count(*), 1.5::real as part, "
             "'NaN'::numeric as odd "
             "from festina_people",
             "[{\"total\":3,\"count\":3,\"part\":1.5,\"odd\":\"NaN\"}]");
    query_is("select name from festina_people where id > 99", "[]");
    query_is("select 1 as n; -- a comment may follow", "[{\"n\":1}]");

    festrt_query_begin(false);
    sql("select name from festina_people where id = ");
    festrt_query_integer(2);
    sql(" and score > ");
    festrt_query_decimal(1.5);
    sql(" and ok = ");
    festrt_query_boolean(false);
    rows_are("[{\"name\":\"Zo\xc3\xab\"}]");

    /* A decimal goes whole, not cut to a shorter kind of number. */
    festrt_query_begin(false);
    sql("select ");
    festrt_query_decimal(0.1);
    sql(" = 0.1::float8 as same, ");
    festrt_query_integer(INT64_MIN);
    sql(" + 1 as low");
    rows_are("[{\"same\":true,\"low\":-9223372036854775807}]");

    /* A value where SQL takes a name only works pasted in. */
    festrt_query_begin(true);
    sql("select ");
    festrt_query_text("name", 4);
    sql(" from ");
    festrt_query_text("festina_people", 14);
    sql(" where id = ");
    festrt_query_integer(2);
    sql(" and score > ");
    festrt_query_decimal(1.5);
    sql(" and ok = ");
    festrt_query_boolean(false);
    rows_are("[{\"name\":\"Zo\xc3\xab\"}]");

    run("update festina_people set ok = true where id > 1");
    CHECK(festrt_changed_rows(NULL) == 2);
    festrt_query_begin(false);
    sql("insert into festina_people (name) values ('New') returning id, name");
    rows_are("[{\"id\":4,\"name\":\"New\"}]");
    CHECK(festrt_changed_rows(NULL) == 1);
    run("delete from festina_people where id = 4");
    CHECK(festrt_changed_rows(NULL) == 1);

    /* Many rows, and a value far larger than one message's first read. */
    query_is("select count(*) as n from (select generate_series(1, 5000)) as many",
             "[{\"n\":5000}]");
    {
        FestGroup rows = {NULL, 0, 0, 0, 0};
        festrt_group_assign(&rows, 6);
        festrt_query_begin(false);
        sql("select n, repeat('x', 3000) as wide from generate_series(1, 2000) as "
            "n");
        festrt_query_run(NULL, &rows, 0);
        CHECK(festrt_group_count(&rows) == 2000);
        festrt_group_free(&rows);
    }

    /* A failed query leaves the connection ready for the next. */
    stops(runs, "select * from festina_userz",
          "query failed: relation \"festina_userz\" does not exist.");
    stops(runs, "selec 1", "query failed: syntax error at or near \"selec\".");
    stops(runs, "", "query failed: there is no SQL to run.");
    stops(runs, "  -- nothing but a comment", "query failed: there is no SQL to run.");
    stops(runs, "select 1; select 2",
          "query failed: a query runs one statement, and this SQL has more than "
          "one.");
    stops(runs, "insert into festina_people (id, name) values (1, 'again')",
          "query failed: duplicate key value violates unique constraint "
          "\"festina_people_pkey\".");
    stops(runs, "select 1/0", "query failed: division by zero.");
    stops(binds_wrongly, "", "query failed: a value can only stand where SQL expects a value.");
    stops(binds_untyped, "",
          "query failed: could not determine data type of parameter $1. Give the value a type "
          "in the SQL, as in ::text.");
    query_is("select 1 as still", "[{\"still\":1}]");
    run("select name from festina_people"); /* rows nobody keeps */
    query_is("select 2 as still", "[{\"still\":2}]");

    /* A connection the server ends is gone: the query fails, and so does
     * the next, until the program connects again. */
    stops(runs, "select pg_terminate_backend(pg_backend_pid())",
          "query failed: the connection to the database was lost.");
    {
        FestText kept = {NULL, 0, 0};
        int64_t line = -1;
        festrt_catch(NULL, true);
        run("select pg_terminate_backend(pg_backend_pid())");
        CHECK(festrt_take_failure(&kept, &line));
        run("select 1");
        CHECK(festrt_take_failure(&kept, &line));
        festrt_catch(NULL, false);
        festrt_append_text(&kept, "", 1);
        CHECK_STR(kept.data != NULL ? kept.data : "",
                  "no database is connected: \"connect\" comes before a query.");
        festrt_text_free(&kept);
        connects(server);
        query_is("select 3 as back", "[{\"back\":3}]");
    }

    /* Connecting: by the local socket too, and what can go wrong. */
    if (socket_string != NULL) {
        connects(socket_string);
        query_is("select count(*) as n from festina_people", "[{\"n\":3}]");
    }
    connects(server);
    stops(pools, "0", "a pool holds from 1 to 1000 connections, not 0.");
    stops(pools, "1001", "a pool holds from 1 to 1000 connections, not 1001.");
    stops(connects_as, "postgres://festina:wrong@127.0.0.1:%d/postgres",
          "can't connect to PostgreSQL at 127.0.0.1: password authentication "
          "failed for user "
          "\"festina\".");
    stops(connects_as, "postgres://festina@127.0.0.1:%d/postgres",
          "can't connect to PostgreSQL at 127.0.0.1: the server asks for a "
          "password, and the "
          "connection string has none.");
    stops(connects_as, "postgres://festina:secret@127.0.0.1:%d/no_such_database",
          "can't connect to PostgreSQL at 127.0.0.1: database "
          "\"no_such_database\" does not "
          "exist.");
    /* After a connect that failed there is no connection. */
    snprintf(message, sizeof message, "%s",
             "no database is connected: \"connect\" comes before "
             "a query.");
    stops(run, "select 1", message);

    encrypts();
    connects(server);
    run("drop table festina_people");
    festrt_disconnect();
    festrt_disconnect();
}

static void no_port(const char *unused)
{
    (void)unused;
    connects("postgres://festina:secret@127.0.0.1:1/postgres");
}

static void no_socket(const char *unused)
{
    (void)unused;
    connects("host=/tmp/festina-no-such-folder dbname=app");
}

void test_postgres(void)
{
    festrt_set_source("app.fest", true);
    hashes();
    strings();
    setenv("USER", "me", 1);
    /* These need no server: nothing is listening, the string is no
     * string, and a server elsewhere needs what Festina can't do yet. */
    stops(no_port, "", "can't connect to PostgreSQL at 127.0.0.1: connection refused.");
    stops(no_socket, "",
          "can't connect to PostgreSQL at /tmp/festina-no-such-folder: "
          "connection refused.");
    stops(connects, "nonsense",
          "can't connect to PostgreSQL: the connection string is neither a "
          "postgres:// address "
          "nor words such as host=localhost dbname=app.");
    stops(connects, "postgres://db.example.com/app?sslmode=disable",
          "sslmode=disable leaves the connection to db.example.com unencrypted; run with "
          "--allow-unencrypted-postgres to allow that.");
    stops(connects, "postgres://localhost:1/app?sslmode=require",
          "can't connect to PostgreSQL at localhost: connection refused.");
    stops(connects, "postgres://127.0.0.1:1/app?sslmode=sometimes",
          "can't connect to PostgreSQL at 127.0.0.1: sslmode=sometimes is no mode; the modes "
          "are disable, allow, prefer, require, verify-ca and verify-full.");
    stops(connects, "postgres://127.0.0.1:1/app?sslmode=require&sslrootcert=system",
          "can't connect to PostgreSQL at 127.0.0.1: sslrootcert=system goes with "
          "sslmode=verify-full.");
    {
        char program[] = "--allow-unencrypted-postgres", other[] = "--allow",
             flag[] = "--allow-unencrypted-postgres";
        char *without[] = {program, other, NULL};
        char *with[] = {program, other, flag, NULL};
        festrt_set_arguments(2, without); /* the program's own name is no flag */
        stops(connects, "postgres://0.0.0.0:1/app?sslmode=disable",
              "sslmode=disable leaves the connection to 0.0.0.0 unencrypted; run with "
              "--allow-unencrypted-postgres to allow that.");
        festrt_set_arguments(3, with);
        stops(connects, "postgres://0.0.0.0:1/app?sslmode=disable",
              "can't connect to PostgreSQL at 0.0.0.0: connection refused.");
        festrt_set_arguments(0, NULL);
    }
    modes();
    unoffered();
    server = getenv("FESTINA_TEST_POSTGRES");
    if (server != NULL && server[0] != '\0') {
        with_server();
    }
}
