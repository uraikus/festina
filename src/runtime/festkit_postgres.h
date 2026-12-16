/* The postgres kit (specification.md 3.18 and 3.27): `connect to postgres`
 * and `query` on such a connection. The client is Festina's own: it speaks
 * PostgreSQL's wire protocol, so a program that uses it needs nothing
 * installed. */
#ifndef FESTKIT_POSTGRES_H
#define FESTKIT_POSTGRES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "festrt.h"

/* Connects to the server a connection string names, after closing any
 * connection the program has. `connections` is how many the pool may
 * hold. */
void festkit_postgres_connect(const char *string, uint64_t length, int64_t connections,
                              uint32_t location);

/* ---- What follows is the kit's own, declared for its tests. ---- */

/* Where a connection string leads. Every text is the kit's own copy. */
typedef struct {
    char *host;     /* a name or an address; a folder, for a local socket */
    char *port;
    char *user;
    char *password; /* NULL for none */
    char *database;
    char *sslmode;  /* NULL when the string doesn't say */
    char *roots;    /* sslrootcert: a file of authorities, or NULL */
    bool socket;    /* `host` is the folder of a local socket */
} FestPostgresTarget;

/* Reads a connection string, in either of PostgreSQL's two forms: a URL,
 * `postgres://user:password@host:port/database?sslmode=…`, or words,
 * `host=… port=… user=… password=… dbname=…`. False, with `*problem` saying
 * why in a sentence without its full stop, when it is neither. */
bool festkit_postgres_parse(const char *string, size_t length, FestPostgresTarget *target,
                            const char **problem);
void festkit_postgres_target_free(FestPostgresTarget *target);
/* Whether the server is on this machine: a local socket, `localhost`,
 * `127.0.0.1` or `::1`. */
bool festkit_postgres_local(const FestPostgresTarget *target);

void festkit_postgres_md5(const void *data, size_t length, char hex[33]);
void festkit_postgres_sha256(const void *data, size_t length, uint8_t digest[32]);
void festkit_postgres_hmac(const void *key, size_t key_length, const void *data, size_t length,
                           uint8_t digest[32]);
/* The password as SCRAM salts it: PBKDF2 with HMAC-SHA-256. */
void festkit_postgres_salted(const char *password, const uint8_t *salt, size_t salt_length,
                             uint32_t rounds, uint8_t digest[32]);
/* The client's last SCRAM message, from its first one without the header
 * (`n=,r=…`) and the server's first. Writes it into `final`, and what the
 * server must answer with into `server_signature`. False when the
 * server's message is no SCRAM message, or doesn't carry on from the
 * client's. */
bool festkit_postgres_scram(const char *password, const char *client_first,
                            const char *server_first, char *final, size_t final_size,
                            uint8_t server_signature[32]);
/* How many rows a command changed, from the tag the server ends it with,
 * such as `INSERT 0 3` or `UPDATE 2`; 0 for one that only reads. */
/* True when SQL ends inside quoted text, a quoted name or a comment, where
 * a value's placeholder would not be read as one. */
bool festkit_postgres_open(const char *text, size_t length);

/* How a connection is to be encrypted, worked out from the connection
 * string and where the server is (specification.md 3.18). */
typedef struct {
    int wanted;        /* 0 never, 1 when the server offers it, 2 always */
    int check;         /* FESTRT_TLS_UNCHECKED, _AUTHORITY or _HOST */
    const char *roots; /* the file of authorities, or NULL for the system's */
} FestPostgresEncryption;

/* False, with `*problem`, when the string's sslmode is no mode. `open`
 * says that the program may reach a server elsewhere without encryption. */
bool festkit_postgres_encryption(const FestPostgresTarget *target, bool open,
                                 FestPostgresEncryption *encryption, const char **problem);

int64_t festkit_postgres_changed(const char *tag);

#endif
