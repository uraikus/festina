/* The postgres kit: a client for PostgreSQL's wire protocol, version 3
 * (specification.md 3.18). One connection, used by the thread that runs
 * the program: a query is sent and its answer read before the next
 * statement runs. */
#define _POSIX_C_SOURCE 200809L

#include "festkit_postgres.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* ---- MD5 (RFC 1321), for servers that still ask for it ---- */

static uint32_t rotate_left(uint32_t value, unsigned by)
{
    return (value << by) | (value >> (32 - by));
}

static void md5_block(uint32_t state[4], const uint8_t block[64])
{
    static const uint32_t sines[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613,
        0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193,
        0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d,
        0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
        0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122,
        0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
        0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244,
        0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb,
        0xeb86d391};
    static const unsigned shifts[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                        5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    uint32_t words[16];
    for (int i = 0; i < 16; i++) {
        words[i] = (uint32_t)block[i * 4] | ((uint32_t)block[i * 4 + 1] << 8) |
                   ((uint32_t)block[i * 4 + 2] << 16) | ((uint32_t)block[i * 4 + 3] << 24);
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    for (unsigned i = 0; i < 64; i++) {
        uint32_t mixed;
        unsigned word;
        if (i < 16) {
            mixed = (b & c) | (~b & d);
            word = i;
        } else if (i < 32) {
            mixed = (d & b) | (~d & c);
            word = (5 * i + 1) % 16;
        } else if (i < 48) {
            mixed = b ^ c ^ d;
            word = (3 * i + 5) % 16;
        } else {
            mixed = c ^ (b | ~d);
            word = (7 * i) % 16;
        }
        uint32_t next = d;
        d = c;
        c = b;
        b = b + rotate_left(a + mixed + sines[i] + words[word], shifts[i]);
        a = next;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void festkit_postgres_md5(const void *data, size_t length, char hex[33])
{
    uint32_t state[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const uint8_t *bytes = data;
    size_t at = 0;
    for (; at + 64 <= length; at += 64) {
        md5_block(state, bytes + at);
    }
    uint8_t last[128] = {0};
    size_t rest = length - at;
    if (rest > 0) {
        memcpy(last, bytes + at, rest);
    }
    last[rest] = 0x80;
    size_t padded = rest < 56 ? 64 : 128;
    uint64_t bits = (uint64_t)length * 8;
    for (int i = 0; i < 8; i++) {
        last[padded - 8 + (size_t)i] = (uint8_t)(bits >> (8 * i));
    }
    md5_block(state, last);
    if (padded == 128) {
        md5_block(state, last + 64);
    }
    for (int i = 0; i < 16; i++) {
        snprintf(hex + i * 2, 3, "%02x", (unsigned)((state[i / 4] >> (8 * (i % 4))) & 0xFF));
    }
}

/* ---- SHA-256 (FIPS 180-4), HMAC (RFC 2104) and PBKDF2, for SCRAM ---- */

static uint32_t rotate_right(uint32_t value, unsigned by)
{
    return (value >> by) | (value << (32 - by));
}

static void sha256_block(uint32_t state[8], const uint8_t block[64])
{
    static const uint32_t rounds[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
    uint32_t words[64];
    for (int i = 0; i < 16; i++) {
        words[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
                   ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotate_right(words[i - 15], 7) ^ rotate_right(words[i - 15], 18) ^
                      (words[i - 15] >> 3);
        uint32_t s1 = rotate_right(words[i - 2], 17) ^ rotate_right(words[i - 2], 19) ^
                      (words[i - 2] >> 10);
        words[i] = words[i - 16] + s0 + words[i - 7] + s1;
    }
    uint32_t v[8];
    memcpy(v, state, sizeof v);
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = rotate_right(v[4], 6) ^ rotate_right(v[4], 11) ^ rotate_right(v[4], 25);
        uint32_t choice = (v[4] & v[5]) ^ (~v[4] & v[6]);
        uint32_t first = v[7] + s1 + choice + rounds[i] + words[i];
        uint32_t s0 = rotate_right(v[0], 2) ^ rotate_right(v[0], 13) ^ rotate_right(v[0], 22);
        uint32_t majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        uint32_t second = s0 + majority;
        v[7] = v[6];
        v[6] = v[5];
        v[5] = v[4];
        v[4] = v[3] + first;
        v[3] = v[2];
        v[2] = v[1];
        v[1] = v[0];
        v[0] = first + second;
    }
    for (int i = 0; i < 8; i++) {
        state[i] += v[i];
    }
}

/* SHA-256 of two pieces, one after the other; either may be empty. */
static void sha256_two(const void *first, size_t first_length, const void *second,
                       size_t second_length, uint8_t digest[32])
{
    uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                         0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block[64];
    size_t filled = 0;
    const uint8_t *pieces[2] = {first, second};
    size_t lengths[2] = {first_length, second_length};
    for (int piece = 0; piece < 2; piece++) {
        for (size_t i = 0; i < lengths[piece]; i++) {
            block[filled++] = pieces[piece][i];
            if (filled == 64) {
                sha256_block(state, block);
                filled = 0;
            }
        }
    }
    uint64_t bits = ((uint64_t)first_length + second_length) * 8;
    block[filled++] = 0x80;
    if (filled > 56) {
        memset(block + filled, 0, 64 - filled);
        sha256_block(state, block);
        filled = 0;
    }
    memset(block + filled, 0, 56 - filled);
    for (int i = 0; i < 8; i++) {
        block[56 + i] = (uint8_t)(bits >> (8 * (7 - i)));
    }
    sha256_block(state, block);
    for (int i = 0; i < 32; i++) {
        digest[i] = (uint8_t)(state[i / 4] >> (8 * (3 - i % 4)));
    }
}

void festkit_postgres_sha256(const void *data, size_t length, uint8_t digest[32])
{
    sha256_two(data, length, NULL, 0, digest);
}

void festkit_postgres_hmac(const void *key, size_t key_length, const void *data, size_t length,
                           uint8_t digest[32])
{
    uint8_t padded[64] = {0}, inner[64], outer[64], first[32];
    if (key_length > 64) {
        festkit_postgres_sha256(key, key_length, padded);
    } else if (key_length > 0) {
        memcpy(padded, key, key_length);
    }
    for (int i = 0; i < 64; i++) {
        inner[i] = padded[i] ^ 0x36;
        outer[i] = padded[i] ^ 0x5c;
    }
    sha256_two(inner, 64, data, length, first);
    sha256_two(outer, 64, first, 32, digest);
}

void festkit_postgres_salted(const char *password, const uint8_t *salt, size_t salt_length,
                             uint32_t rounds, uint8_t digest[32])
{
    uint8_t block[260], last[32];
    size_t used = salt_length < 256 ? salt_length : 256;
    if (used > 0) {
        memcpy(block, salt, used);
    }
    block[used] = 0;
    block[used + 1] = 0;
    block[used + 2] = 0;
    block[used + 3] = 1;
    festkit_postgres_hmac(password, strlen(password), block, used + 4, last);
    memcpy(digest, last, 32);
    for (uint32_t i = 1; i < rounds; i++) {
        festkit_postgres_hmac(password, strlen(password), last, 32, last);
        for (int k = 0; k < 32; k++) {
            digest[k] ^= last[k];
        }
    }
}

static const char base64_letters[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* Writes the bytes as base64, with its ending zero; `out` holds at least
 * 4 * ((length + 2) / 3) + 1. */
static void base64_write(const uint8_t *data, size_t length, char *out)
{
    size_t at = 0;
    for (size_t i = 0; i < length; i += 3) {
        uint32_t three = (uint32_t)data[i] << 16;
        if (i + 1 < length) {
            three |= (uint32_t)data[i + 1] << 8;
        }
        if (i + 2 < length) {
            three |= data[i + 2];
        }
        out[at++] = base64_letters[(three >> 18) & 63];
        out[at++] = base64_letters[(three >> 12) & 63];
        out[at++] = i + 1 < length ? base64_letters[(three >> 6) & 63] : '=';
        out[at++] = i + 2 < length ? base64_letters[three & 63] : '=';
    }
    out[at] = '\0';
}

/* Reads base64 into `out`, of `size` bytes. The number of bytes, or -1
 * when the text is no base64 or doesn't fit. */
static long base64_read(const char *text, size_t length, uint8_t *out, size_t size)
{
    size_t at = 0;
    uint32_t held = 0;
    int bits = 0;
    for (size_t i = 0; i < length && text[i] != '='; i++) {
        const char *found = text[i] != '\0' ? strchr(base64_letters, text[i]) : NULL;
        if (found == NULL) {
            return -1;
        }
        held = (held << 6) | (uint32_t)(found - base64_letters);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (at == size) {
                return -1;
            }
            out[at++] = (uint8_t)(held >> bits);
        }
    }
    return (long)at;
}

bool festkit_postgres_scram(const char *password, const char *client_first,
                            const char *server_first, char *final, size_t final_size,
                            uint8_t server_signature[32])
{
    /* r=<nonce>,s=<salt>,i=<rounds> */
    const char *nonce = strncmp(server_first, "r=", 2) == 0 ? server_first + 2 : NULL;
    const char *salt_at = nonce != NULL ? strstr(nonce, ",s=") : NULL;
    const char *rounds_at = salt_at != NULL ? strstr(salt_at + 3, ",i=") : NULL;
    const char *ours = strstr(client_first, "r=");
    if (rounds_at == NULL || ours == NULL) {
        return false;
    }
    size_t nonce_length = (size_t)(salt_at - nonce);
    size_t ours_length = strlen(ours + 2);
    /* The server's nonce carries on from the client's, or it is not
     * answering this client. */
    if (nonce_length <= ours_length || strncmp(nonce, ours + 2, ours_length) != 0) {
        return false;
    }
    uint8_t salt[256];
    long salt_length = base64_read(salt_at + 3, (size_t)(rounds_at - salt_at - 3), salt, sizeof salt);
    char *end = NULL;
    unsigned long rounds = strtoul(rounds_at + 3, &end, 10);
    if (salt_length <= 0 || rounds == 0 || rounds > 10000000 || end == rounds_at + 3 ||
        (*end != '\0' && *end != ',')) {
        return false;
    }
    int written = snprintf(final, final_size, "c=biws,r=%.*s", (int)nonce_length, nonce);
    if (written < 0 || (size_t)written + 50 > final_size) {
        return false;
    }
    size_t message_size = strlen(client_first) + strlen(server_first) + (size_t)written + 3;
    char *message = malloc(message_size);
    if (message == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    snprintf(message, message_size, "%s,%s,%s", client_first, server_first, final);
    uint8_t salted[32], client_key[32], stored_key[32], signature[32], server_key[32], proof[32];
    festkit_postgres_salted(password, salt, (size_t)salt_length, (uint32_t)rounds, salted);
    festkit_postgres_hmac(salted, 32, "Client Key", 10, client_key);
    festkit_postgres_sha256(client_key, 32, stored_key);
    festkit_postgres_hmac(stored_key, 32, message, strlen(message), signature);
    for (int i = 0; i < 32; i++) {
        proof[i] = client_key[i] ^ signature[i];
    }
    festkit_postgres_hmac(salted, 32, "Server Key", 10, server_key);
    festkit_postgres_hmac(server_key, 32, message, strlen(message), server_signature);
    free(message);
    char encoded[48];
    base64_write(proof, 32, encoded);
    snprintf(final + written, final_size - (size_t)written, ",p=%s", encoded);
    return true;
}

/* ---- Connection strings ---- */

void festkit_postgres_target_free(FestPostgresTarget *target)
{
    free(target->host);
    free(target->port);
    free(target->user);
    free(target->password);
    free(target->database);
    free(target->sslmode);
    free(target->roots);
    memset(target, 0, sizeof *target);
}

static char *copy_of(const char *text, size_t length)
{
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    if (length > 0) {
        memcpy(copy, text, length);
    }
    copy[length] = '\0';
    return copy;
}

static void keep(char **field, char *value)
{
    free(*field);
    *field = value;
}

static int hex_digit(char c)
{
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

/* A copy of a piece of a URL with its %XX escapes read. NULL when an
 * escape is broken or would put a zero byte into the text. */
static char *decoded(const char *text, size_t length)
{
    char *copy = copy_of(text, length);
    size_t out = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] == '%') {
            int high = i + 2 < length ? hex_digit(text[i + 1]) : -1;
            int low = i + 2 < length ? hex_digit(text[i + 2]) : -1;
            if (high < 0 || low < 0 || (high == 0 && low == 0)) {
                free(copy);
                return NULL;
            }
            copy[out++] = (char)(high * 16 + low);
            i += 2;
        } else {
            copy[out++] = text[i];
        }
    }
    copy[out] = '\0';
    return copy;
}

/* Sets what a word of the connection string names. */
static bool set_word(FestPostgresTarget *target, const char *name, size_t name_length,
                     char *value, const char **problem)
{
    static const char *const ignored[] = {"application_name", "connect_timeout", "options",
                                          "target_session_attrs"};
#define IS(word) (name_length == strlen(word) && memcmp(name, word, name_length) == 0)
    if (IS("host")) {
        keep(&target->host, value);
    } else if (IS("port")) {
        keep(&target->port, value);
    } else if (IS("user")) {
        keep(&target->user, value);
    } else if (IS("password")) {
        keep(&target->password, value);
    } else if (IS("dbname")) {
        keep(&target->database, value);
    } else if (IS("sslmode")) {
        keep(&target->sslmode, value);
    } else if (IS("sslrootcert")) {
        keep(&target->roots, value);
    } else {
        for (size_t i = 0; i < sizeof ignored / sizeof ignored[0]; i++) {
            if (IS(ignored[i])) {
                free(value);
                return true;
            }
        }
        free(value);
        *problem = "the connection string has a word Festina doesn't know";
        return false;
    }
#undef IS
    return true;
}

static bool parse_url(const char *at, const char *end, FestPostgresTarget *target,
                      const char **problem)
{
    static const char *const broken = "the connection string has a broken % escape";
    const char *path = memchr(at, '/', (size_t)(end - at));
    const char *query = memchr(at, '?', (size_t)(end - at));
    const char *authority_end = path != NULL && (query == NULL || path < query) ? path
                                : query != NULL                                ? query
                                                                               : end;
    /* The last `@` ends the user and password, since a password can hold one. */
    const char *host = at;
    for (const char *c = at; c < authority_end; c++) {
        if (*c == '@') {
            host = c + 1;
        }
    }
    if (host > at) {
        const char *colon = memchr(at, ':', (size_t)(host - 1 - at));
        const char *user_end = colon != NULL ? colon : host - 1;
        char *user = decoded(at, (size_t)(user_end - at));
        char *password = colon != NULL ? decoded(colon + 1, (size_t)(host - 1 - colon - 1)) : NULL;
        if (user == NULL || (colon != NULL && password == NULL)) {
            free(user);
            free(password);
            *problem = broken;
            return false;
        }
        if (user[0] != '\0') {
            keep(&target->user, user);
        } else {
            free(user);
        }
        if (password != NULL) {
            keep(&target->password, password);
        }
    }
    /* host, [address] for one with colons in it, and a port */
    const char *host_end = authority_end;
    const char *port = NULL;
    if (host < authority_end && *host == '[') {
        const char *close = memchr(host, ']', (size_t)(authority_end - host));
        if (close == NULL) {
            *problem = "the connection string has an address that is never closed with ]";
            return false;
        }
        port = close + 1 < authority_end && close[1] == ':' ? close + 2 : NULL;
        host++;
        host_end = close;
    } else {
        for (const char *c = host; c < authority_end; c++) {
            if (*c == ':') {
                host_end = c;
                port = c + 1;
                break;
            }
        }
    }
    if (host_end > host) {
        char *name = decoded(host, (size_t)(host_end - host));
        if (name == NULL) {
            *problem = broken;
            return false;
        }
        keep(&target->host, name);
    }
    if (port != NULL && port < authority_end) {
        keep(&target->port, copy_of(port, (size_t)(authority_end - port)));
    }
    if (path != NULL && path == authority_end) {
        const char *path_end = query != NULL ? query : end;
        if (path_end > path + 1) {
            char *name = decoded(path + 1, (size_t)(path_end - path - 1));
            if (name == NULL) {
                *problem = broken;
                return false;
            }
            keep(&target->database, name);
        }
    }
    for (const char *word = query != NULL ? query + 1 : end; word < end;) {
        const char *word_end = memchr(word, '&', (size_t)(end - word));
        word_end = word_end != NULL ? word_end : end;
        const char *equals = memchr(word, '=', (size_t)(word_end - word));
        if (equals == NULL) {
            *problem = "the connection string has a setting with no =";
            return false;
        }
        char *value = decoded(equals + 1, (size_t)(word_end - equals - 1));
        if (value == NULL) {
            *problem = broken;
            return false;
        }
        if (!set_word(target, word, (size_t)(equals - word), value, problem)) {
            return false;
        }
        word = word_end < end ? word_end + 1 : end;
    }
    return true;
}

static bool parse_words(const char *at, const char *end, FestPostgresTarget *target,
                        const char **problem)
{
    while (at < end) {
        while (at < end && (*at == ' ' || *at == '\t')) {
            at++;
        }
        if (at == end) {
            break;
        }
        const char *name = at;
        while (at < end && *at != '=' && *at != ' ' && *at != '\t') {
            at++;
        }
        size_t name_length = (size_t)(at - name);
        while (at < end && (*at == ' ' || *at == '\t')) {
            at++;
        }
        if (at == end || *at != '=' || name_length == 0) {
            *problem = "the connection string is neither a postgres:// address nor words such "
                       "as host=localhost dbname=app";
            return false;
        }
        at++;
        while (at < end && (*at == ' ' || *at == '\t')) {
            at++;
        }
        char *value = malloc((size_t)(end - at) + 1); /* room for all that is left */
        if (value == NULL) {
            festrt_fatal(0, "out of memory.");
        }
        size_t length = 0;
        if (at < end && *at == '\'') {
            at++;
            while (at < end && *at != '\'') {
                if (*at == '\\' && at + 1 < end) {
                    at++;
                }
                value[length++] = *at++;
            }
            if (at == end) {
                free(value);
                *problem = "the connection string has a quote that is never closed";
                return false;
            }
            at++;
        } else {
            while (at < end && *at != ' ' && *at != '\t') {
                if (*at == '\\' && at + 1 < end) {
                    at++;
                }
                value[length++] = *at++;
            }
        }
        value[length] = '\0';
        if (!set_word(target, name, name_length, value, problem)) {
            return false;
        }
    }
    return true;
}

bool festkit_postgres_parse(const char *string, size_t length, FestPostgresTarget *target,
                            const char **problem)
{
    memset(target, 0, sizeof *target);
    const char *at = string, *end = string + length;
    while (at < end && (*at == ' ' || *at == '\t')) {
        at++;
    }
    while (end > at && (end[-1] == ' ' || end[-1] == '\t')) {
        end--;
    }
    bool ok;
    if (memchr(at, '\0', (size_t)(end - at)) != NULL) {
        *problem = "the connection string holds a zero byte";
        ok = false;
    } else if ((size_t)(end - at) >= 11 && memcmp(at, "postgres://", 11) == 0) {
        ok = parse_url(at + 11, end, target, problem);
    } else if ((size_t)(end - at) >= 13 && memcmp(at, "postgresql://", 13) == 0) {
        ok = parse_url(at + 13, end, target, problem);
    } else if (at == end) {
        *problem = "the connection string is empty";
        ok = false;
    } else {
        ok = parse_words(at, end, target, problem);
    }
    if (ok && target->port != NULL) {
        char *rest = NULL;
        long port = strtol(target->port, &rest, 10);
        if (target->port[0] == '\0' || *rest != '\0' || port < 1 || port > 65535) {
            *problem = "the connection string's port is no number from 1 to 65535";
            ok = false;
        }
    }
    if (!ok) {
        festkit_postgres_target_free(target);
        return false;
    }
    /* What the string leaves out is as PostgreSQL's own client has it: the
     * local socket, port 5432, the name of whoever runs the program, and
     * a database named like the user. */
    if (target->user == NULL) {
        const char *user = getenv("USER");
        target->user = copy_of(user != NULL && user[0] != '\0' ? user : "postgres",
                               strlen(user != NULL && user[0] != '\0' ? user : "postgres"));
    }
    if (target->database == NULL) {
        target->database = copy_of(target->user, strlen(target->user));
    }
    if (target->port == NULL) {
        target->port = copy_of("5432", 4);
    }
    if (target->host == NULL) {
        target->host = copy_of("/var/run/postgresql", 19);
    }
    target->socket = target->host[0] == '/';
    return true;
}

bool festkit_postgres_local(const FestPostgresTarget *target)
{
    return target->socket || strcmp(target->host, "localhost") == 0 ||
           strcmp(target->host, "127.0.0.1") == 0 || strcmp(target->host, "::1") == 0;
}

int64_t festkit_postgres_changed(const char *tag)
{
    /* INSERT <oid> <rows>; UPDATE, DELETE, MERGE and COPY <rows>. */
    static const char *const changing[] = {"INSERT ", "UPDATE ", "DELETE ", "MERGE ", "COPY "};
    for (size_t i = 0; i < sizeof changing / sizeof changing[0]; i++) {
        if (strncmp(tag, changing[i], strlen(changing[i])) == 0) {
            const char *number = strrchr(tag, ' ');
            return number != NULL ? strtoll(number + 1, NULL, 10) : 0;
        }
    }
    return 0;
}

/* ---- The connection ---- */

/* Bytes going out or coming in. */
typedef struct {
    uint8_t *data;
    size_t length, capacity;
} Bytes;

static int descriptor = -1;
static void *encrypted = NULL; /* the tls kit's connection over it, when there is one */
static Bytes out = {NULL, 0, 0}, in = {NULL, 0, 0};
static bool lets_go = false;

static void room(Bytes *bytes, size_t more)
{
    if (bytes->length + more > bytes->capacity) {
        size_t capacity = bytes->capacity ? bytes->capacity : 256;
        while (capacity < bytes->length + more) {
            capacity *= 2;
        }
        uint8_t *grown = realloc(bytes->data, capacity);
        if (grown == NULL) {
            festrt_fatal(0, "out of memory.");
        }
        bytes->data = grown;
        bytes->capacity = capacity;
    }
}

static void put_bytes(const void *data, size_t length)
{
    room(&out, length + 1);
    if (length > 0) {
        memcpy(out.data + out.length, data, length);
        out.length += length;
    }
}

static void put_int32(uint32_t value)
{
    uint8_t bytes[4] = {(uint8_t)(value >> 24), (uint8_t)(value >> 16), (uint8_t)(value >> 8),
                        (uint8_t)value};
    put_bytes(bytes, 4);
}

static void put_int16(uint16_t value)
{
    uint8_t bytes[2] = {(uint8_t)(value >> 8), (uint8_t)value};
    put_bytes(bytes, 2);
}

static void put_string(const char *text)
{
    put_bytes(text, strlen(text) + 1);
}

/* Begins a message of the given type (0 for the first one a client
 * sends, which has none); returns where its length goes. */
static size_t begin_message(char type)
{
    if (type != 0) {
        put_bytes(&type, 1);
    }
    size_t at = out.length;
    put_int32(0);
    return at;
}

static void end_message(size_t at)
{
    uint32_t length = (uint32_t)(out.length - at);
    out.data[at] = (uint8_t)(length >> 24);
    out.data[at + 1] = (uint8_t)(length >> 16);
    out.data[at + 2] = (uint8_t)(length >> 8);
    out.data[at + 3] = (uint8_t)length;
}

/* Lets go of the connection without a word to the server. */
static void drop_connection(void)
{
    if (encrypted != NULL) {
        festrt_tls()->end(encrypted);
        encrypted = NULL;
    }
    if (descriptor >= 0) {
        (void)close(descriptor);
        descriptor = -1;
    }
}

static void close_connection(void)
{
    if (descriptor >= 0) {
        /* Terminate: the server ends the session at once. */
        static const uint8_t goodbye[5] = {'X', 0, 0, 0, 4};
        if (encrypted != NULL) {
            (void)festrt_tls()->write(encrypted, goodbye, sizeof goodbye);
        } else {
            (void)send(descriptor, goodbye, sizeof goodbye, MSG_NOSIGNAL);
        }
    }
    drop_connection();
}

/* Sends what has gathered in `out`. False when the connection is gone. */
static bool send_out(void)
{
    size_t sent = 0;
    if (encrypted != NULL) {
        bool went = festrt_tls()->write(encrypted, out.data, out.length);
        out.length = 0;
        return went;
    }
    while (sent < out.length) {
        ssize_t wrote = send(descriptor, out.data + sent, out.length - sent, MSG_NOSIGNAL);
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        if (wrote <= 0) {
            out.length = 0;
            return false;
        }
        sent += (size_t)wrote;
    }
    out.length = 0;
    return true;
}

static bool read_exactly(uint8_t *into, size_t length)
{
    size_t got = 0;
    while (got < length) {
        ssize_t count = encrypted != NULL
                            ? (ssize_t)festrt_tls()->read(encrypted, into + got, length - got)
                            : recv(descriptor, into + got, length - got, 0);
        if (count < 0 && encrypted == NULL && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        got += (size_t)count;
    }
    return true;
}

/* Reads one message into `in`, with a zero after it; its type goes into
 * `*type`. False when the connection is gone or the server sent what is
 * no message. */
static bool read_message(char *type)
{
    uint8_t head[5];
    if (!read_exactly(head, 5)) {
        return false;
    }
    uint32_t length = ((uint32_t)head[1] << 24) | ((uint32_t)head[2] << 16) |
                      ((uint32_t)head[3] << 8) | head[4];
    if (length < 4 || length > 0x40000000) {
        return false;
    }
    in.length = 0;
    room(&in, length);
    if (!read_exactly(in.data, length - 4)) {
        return false;
    }
    in.length = length - 4;
    in.data[in.length] = 0;
    *type = (char)head[0];
    return true;
}

/* The field of an ErrorResponse, in `in`, that has the given letter; "" for none. */
static const char *error_field(char letter)
{
    for (size_t at = 0; at < in.length && in.data[at] != 0;) {
        const char *text = (const char *)in.data + at + 1;
        if ((char)in.data[at] == letter) {
            return text;
        }
        at += strlen(text) + 2;
    }
    return "";
}

static uint32_t int32_at(size_t at)
{
    return at + 4 <= in.length ? ((uint32_t)in.data[at] << 24) | ((uint32_t)in.data[at + 1] << 16) |
                                     ((uint32_t)in.data[at + 2] << 8) | in.data[at + 3]
                               : 0;
}

static uint16_t int16_at(size_t at)
{
    return at + 2 <= in.length ? (uint16_t)(((uint16_t)in.data[at] << 8) | in.data[at + 1]) : 0;
}

/* Opens a socket to the server; -1, with `*reason` saying why. */
static int open_socket(const FestPostgresTarget *target, const char **reason)
{
    if (target->socket) {
        struct sockaddr_un address;
        memset(&address, 0, sizeof address);
        address.sun_family = AF_UNIX;
        int written = snprintf(address.sun_path, sizeof address.sun_path, "%s/.s.PGSQL.%s",
                               target->host, target->port);
        if (written < 0 || (size_t)written >= sizeof address.sun_path) {
            *reason = "the socket's path is too long";
            return -1;
        }
        int made = socket(AF_UNIX, SOCK_STREAM, 0);
        if (made >= 0 && connect(made, (struct sockaddr *)&address, sizeof address) == 0) {
            (void)fcntl(made, F_SETFD, FD_CLOEXEC);
            return made;
        }
        *reason = errno == ENOENT || errno == ECONNREFUSED ? "connection refused"
                  : errno == EACCES                        ? "permission was denied"
                                                           : strerror(errno);
        if (made >= 0) {
            (void)close(made);
        }
        return -1;
    }
    struct addrinfo hints, *found = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(target->host, target->port, &hints, &found) != 0 || found == NULL) {
        *reason = "the host's name is not known";
        return -1;
    }
    int made = -1;
    *reason = "connection refused";
    for (const struct addrinfo *one = found; one != NULL && made < 0; one = one->ai_next) {
        made = socket(one->ai_family, one->ai_socktype, one->ai_protocol);
        if (made >= 0 && connect(made, one->ai_addr, one->ai_addrlen) != 0) {
            *reason = errno == ECONNREFUSED ? "connection refused" : strerror(errno);
            (void)close(made);
            made = -1;
        }
    }
    freeaddrinfo(found);
    if (made >= 0) {
        (void)fcntl(made, F_SETFD, FD_CLOEXEC);
    }
    return made;
}

/* Sends a password message: type `p`, then the bytes. */
static bool send_password(const void *data, size_t length)
{
    size_t at = begin_message('p');
    put_bytes(data, length);
    end_message(at);
    return send_out();
}

/* Goes through the server's questions until it is ready for a query.
 * NULL when it is; otherwise why not, which may be text in `said`. */
static const char *sign_in(const FestPostgresTarget *target, char *said, size_t said_size)
{
    static const char *const lost = "the server closed the connection";
    const char *password = target->password != NULL ? target->password : "";
    char client_first[80] = "";
    uint8_t expected[32];
    bool expects = false;
    /* The startup message: protocol 3.0, then names and values. */
    size_t at = begin_message(0);
    put_int32(196608);
    put_string("user");
    put_string(target->user);
    put_string("database");
    put_string(target->database);
    put_string("client_encoding");
    put_string("UTF8");
    put_bytes("", 1);
    end_message(at);
    if (!send_out()) {
        return lost;
    }
    for (;;) {
        char type;
        if (!read_message(&type)) {
            return lost;
        }
        if (type == 'E') {
            snprintf(said, said_size, "%.400s", error_field('M'));
            return said;
        }
        if (type == 'Z') {
            return NULL;
        }
        if (type != 'R') {
            continue; /* settings, the key for cancelling, notices */
        }
        uint32_t asks = int32_at(0);
        if (asks == 0) {
            continue; /* signed in */
        }
        if ((asks == 3 || asks == 5 || asks == 10) && target->password == NULL) {
            return "the server asks for a password, and the connection string has none";
        }
        if (asks == 3) {
            if (!send_password(password, strlen(password) + 1)) {
                return lost;
            }
        } else if (asks == 5 && in.length >= 8) {
            /* "md5", then the MD5 of: the MD5 of password and user, and the salt. */
            char inner[33], answer[36] = "md5";
            size_t size = strlen(password) + strlen(target->user);
            char *joined = copy_of(password, size);
            memcpy(joined + strlen(password), target->user, strlen(target->user));
            festkit_postgres_md5(joined, size, inner);
            free(joined);
            char salted[36];
            memcpy(salted, inner, 32);
            memcpy(salted + 32, in.data + 4, 4);
            festkit_postgres_md5(salted, 36, answer + 3);
            if (!send_password(answer, 36)) {
                return lost;
            }
        } else if (asks == 10) {
            /* SASL: the mechanisms the server takes, each ended by a zero. */
            bool offered = false;
            for (size_t i = 4; i < in.length && in.data[i] != 0;
                 i += strlen((const char *)in.data + i) + 1) {
                offered = offered || strcmp((const char *)in.data + i, "SCRAM-SHA-256") == 0;
            }
            uint8_t nonce[18];
            char encoded[28];
            if (!offered) {
                return "the server asks for a way of signing in that Festina doesn't have";
            }
            festrt_random_bytes(nonce, sizeof nonce); /* from the system's secure source */
            base64_write(nonce, sizeof nonce, encoded);
            snprintf(client_first, sizeof client_first, "n=,r=%s", encoded);
            size_t message = begin_message('p');
            put_string("SCRAM-SHA-256");
            put_int32((uint32_t)strlen(client_first) + 3);
            put_bytes("n,,", 3);
            put_bytes(client_first, strlen(client_first));
            end_message(message);
            if (!send_out()) {
                return lost;
            }
        } else if (asks == 11 && client_first[0] != '\0') {
            char final[400];
            if (!festkit_postgres_scram(password, client_first, (const char *)in.data + 4, final,
                                        sizeof final, expected)) {
                return "the server's answer while signing in made no sense";
            }
            expects = true;
            if (!send_password(final, strlen(final))) {
                return lost;
            }
        } else if (asks == 12 && expects) {
            /* v=<the server's signature>: the server knows the password too. */
            uint8_t given[40];
            const char *text = (const char *)in.data + 4;
            long length = strncmp(text, "v=", 2) == 0
                              ? base64_read(text + 2, strlen(text + 2), given, sizeof given)
                              : -1;
            if (length != 32 || memcmp(given, expected, 32) != 0) {
                return "the server could not show that it knows the password";
            }
        } else {
            return "the server asks for a way of signing in that Festina doesn't have";
        }
    }
}

/* ---- Queries ---- */

/* One value of the query being built. */
typedef struct {
    uint32_t type; /* the server's number for its type; 0 to have it worked out */
    size_t at, length; /* its text, in `values` */
} Sent;

static FestText sql = {NULL, 0, 0};
static FestText values = {NULL, 0, 0};
static Sent *sent = NULL;
static size_t sent_count = 0, sent_capacity = 0;
static bool pasting = false;

static void at_exit(void)
{
    close_connection();
    festrt_text_free(&sql);
    festrt_text_free(&values);
    free(sent);
    sent = NULL;
    sent_count = sent_capacity = 0;
    free(out.data);
    free(in.data);
    out = (Bytes){NULL, 0, 0};
    in = (Bytes){NULL, 0, 0};
}

static void let_go_at_exit(void)
{
    if (!lets_go) {
        lets_go = true;
        atexit(at_exit);
    }
}

bool festkit_postgres_open(const char *text, size_t length)
{
    size_t i = 0;
    while (i < length) {
        char c = text[i];
        if (c == '\'' || c == '"') {
            /* Text or a quoted name: a doubled quote is part of it, and in
             * text marked E, so is whatever follows a backslash. */
            bool escapes = c == '\'' && i > 0 && (text[i - 1] == 'E' || text[i - 1] == 'e') &&
                           (i < 2 || !(isalnum((unsigned char)text[i - 2]) || text[i - 2] == '_'));
            for (i++;; i++) {
                if (i >= length) {
                    return true;
                }
                if (escapes && text[i] == '\\') {
                    i++;
                } else if (text[i] == c) {
                    if (i + 1 < length && text[i + 1] == c) {
                        i++;
                    } else {
                        break;
                    }
                }
            }
            i++;
        } else if (c == '-' && i + 1 < length && text[i + 1] == '-') {
            while (i < length && text[i] != '\n') {
                i++;
            }
            if (i >= length) {
                return true;
            }
        } else if (c == '/' && i + 1 < length && text[i + 1] == '*') {
            /* PostgreSQL's comments nest. */
            size_t depth = 1;
            for (i += 2; depth > 0; i++) {
                if (i + 1 >= length) {
                    return true;
                }
                if (text[i] == '/' && text[i + 1] == '*') {
                    depth++;
                    i++;
                } else if (text[i] == '*' && text[i + 1] == '/') {
                    depth--;
                    i++;
                }
            }
        } else if (c == '$' && (i == 0 || !(isalnum((unsigned char)text[i - 1]) ||
                                            text[i - 1] == '_' || text[i - 1] == '$'))) {
            /* $tag$ opens text that the same $tag$ closes; $1 is a value. */
            size_t end = i + 1;
            while (end < length && (isalnum((unsigned char)text[end]) || text[end] == '_')) {
                end++;
            }
            if (end >= length || text[end] != '$' || isdigit((unsigned char)text[i + 1])) {
                i = end;
                continue;
            }
            size_t tag = end + 1 - i, close = end + 1;
            while (close + tag <= length && memcmp(text + close, text + i, tag) != 0) {
                close++;
            }
            if (close + tag > length) {
                return true;
            }
            i = close + tag;
        } else {
            i++;
        }
    }
    return false;
}

static bool misplaced = false; /* a value of this query stands inside text or a comment */

static void begin(bool unsafe)
{
    let_go_at_exit();
    misplaced = false;
    sql.length = 0;
    values.length = 0;
    sent_count = 0;
    pasting = unsafe;
}

static void add_sql(const char *data, uint64_t length)
{
    festrt_append_text(&sql, data, length);
}

/* Notes a value whose text has just been put at the end of `values`, and
 * puts its placeholder, `$1` for the first, into the SQL. */
static void placeholder(uint32_t type, size_t from)
{
    if (sent_count == sent_capacity) {
        size_t capacity = sent_capacity ? sent_capacity * 2 : 8;
        Sent *grown = realloc(sent, capacity * sizeof *grown);
        if (grown == NULL) {
            festrt_fatal(0, "out of memory.");
        }
        sent = grown;
        sent_capacity = capacity;
    }
    sent[sent_count++] = (Sent){type, from, (size_t)values.length - from};
    /* Inside quoted text or a comment the server would see no value, and
     * would use or ignore this one as its type happened to allow. */
    misplaced = misplaced || festkit_postgres_open(sql.data, (size_t)sql.length);
    festrt_append_text(&sql, "$", 1);
    festrt_append_integer(&sql, (int64_t)sent_count);
}

static void add_text(const char *data, uint64_t length)
{
    FestText *into = pasting ? &sql : &values;
    size_t from = (size_t)values.length;
    festrt_append_text(into, data, length);
    if (!pasting) {
        placeholder(0, from); /* the server reads it as what the SQL needs there */
    }
}

static void add_integer(int64_t value)
{
    size_t from = (size_t)values.length;
    festrt_append_integer(pasting ? &sql : &values, value);
    if (!pasting) {
        placeholder(20, from); /* int8 */
    }
}

static void add_decimal(double value)
{
    size_t from = (size_t)values.length;
    festrt_append_decimal(pasting ? &sql : &values, value);
    if (!pasting) {
        placeholder(701, from); /* float8 */
    }
}

static void add_boolean(bool value)
{
    size_t from = (size_t)values.length;
    festrt_append_boolean(pasting ? &sql : &values, value);
    if (!pasting) {
        placeholder(16, from); /* bool */
    }
}

/* What one column of the answer is. */
typedef struct {
    char *name;
    uint32_t type;
} Column;

static void free_columns(Column *columns, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        free(columns[i].name);
    }
    free(columns);
}

/* Reads a RowDescription, in `in`. */
static Column *read_columns(size_t *count)
{
    size_t fields = int16_at(0);
    Column *columns = calloc(fields ? fields : 1, sizeof *columns);
    if (columns == NULL) {
        festrt_fatal(0, "out of memory.");
    }
    size_t at = 2;
    *count = 0;
    for (size_t i = 0; i < fields && at < in.length; i++) {
        const char *name = (const char *)in.data + at;
        size_t length = strlen(name);
        if (at + length + 1 + 18 > in.length) {
            break;
        }
        columns[i].name = copy_of(name, length);
        columns[i].type = int32_at(at + length + 1 + 6);
        at += length + 1 + 18;
        *count = i + 1;
    }
    return columns;
}

/* One DataRow, in `in`, as a thing: a property for each column that holds
 * a value. Whole numbers become integers, other numbers decimals, true and
 * false booleans, and everything else text as the server writes it. */
static void add_row(const Column *columns, size_t count, FestGroup *rows)
{
    FestThing *thing = NULL;
    festrt_thing_assign(&thing);
    size_t fields = int16_at(0), at = 2;
    for (size_t i = 0; i < fields && i < count && at + 4 <= in.length; i++) {
        uint32_t length = int32_at(at);
        at += 4;
        if (length == 0xFFFFFFFF) {
            continue; /* a null is left out: the property reads as missing */
        }
        if (length > in.length - at) {
            break;
        }
        const char *text = (const char *)in.data + at;
        at += length;
        FestProperty *property = festrt_thing_add(thing, columns[i].name, strlen(columns[i].name));
        uint32_t type = columns[i].type;
        int64_t integer = 0;
        double decimal = 0;
        if ((type == 20 || type == 21 || type == 23 || type == 26) &&
            festrt_parse_integer(text, length, &integer)) {
            property->type = 2;
            property->value.integer = integer;
        } else if ((type == 700 || type == 701 || type == 1700) &&
                   festrt_parse_decimal(text, length, &decimal)) {
            property->type = 3;
            property->value.decimal = decimal;
        } else if (type == 16 && length == 1) {
            property->type = 4;
            property->value.boolean = text[0] == 't';
        } else {
            property->type = 1;
            festrt_text_set(&property->value.text, text, length);
        }
    }
    festrt_group_add_thing(rows, thing);
    festrt_thing_free(&thing); /* the group holds it now */
}

static void run(FestContext *context, FestGroup *rows, uint32_t location)
{
    if (descriptor < 0) {
        festrt_fail(location, "no database is connected: \"connect\" comes before a query.");
        return;
    }
    if (misplaced) {
        festrt_fail(location, "query failed: a value can only stand where SQL expects a value.");
        return;
    }
    if (sent_count > 65535) {
        festrt_fail(location, "query failed: it has more values than PostgreSQL takes.");
        return;
    }
    out.length = 0;
    /* Parse: an unnamed statement, its SQL, and each value's type. */
    size_t at = begin_message('P');
    put_bytes("", 1);
    put_bytes(sql.data != NULL ? sql.data : "", (size_t)sql.length);
    put_bytes("", 1);
    put_int16((uint16_t)sent_count);
    for (size_t i = 0; i < sent_count; i++) {
        put_int32(sent[i].type);
    }
    end_message(at);
    /* Bind: the values, as text, and the answer as text too. */
    at = begin_message('B');
    put_bytes("", 1);
    put_bytes("", 1);
    put_int16(0);
    put_int16((uint16_t)sent_count);
    for (size_t i = 0; i < sent_count; i++) {
        put_int32((uint32_t)sent[i].length);
        put_bytes(values.data != NULL ? values.data + sent[i].at : "", sent[i].length);
    }
    put_int16(0);
    end_message(at);
    at = begin_message('D'); /* Describe the portal: which columns come back */
    put_bytes("P", 2);
    end_message(at);
    at = begin_message('E'); /* Execute, with no limit on the rows */
    put_bytes("", 1);
    put_int32(0);
    end_message(at);
    at = begin_message('S'); /* Sync: the server answers, and is ready again */
    end_message(at);

    char failure[600] = "";
    bool failed = false, lost = !send_out();
    Column *columns = NULL;
    size_t column_count = 0;
    int64_t changed = 0;
    if (rows != NULL && !lost) {
        festrt_group_free(rows);
        festrt_group_assign(rows, 6);
    }
    while (!lost) {
        char type;
        if (!read_message(&type)) {
            lost = true;
        } else if (type == 'Z') {
            break;
        } else if (type == 'T') {
            free_columns(columns, column_count);
            columns = read_columns(&column_count);
        } else if (type == 'D' && rows != NULL && columns != NULL && !failed) {
            add_row(columns, column_count, rows);
        } else if (type == 'C') {
            changed = festkit_postgres_changed((const char *)in.data);
        } else if (type == 'I' && !failed) {
            failed = true;
            snprintf(failure, sizeof failure, "query failed: there is no SQL to run.");
        } else if (type == 'E' && !failed) {
            const char *message = error_field('M');
            failed = true;
            if (strncmp(message, "cannot insert multiple commands", 31) == 0) {
                message = "a query runs one statement, and this SQL has more than one";
            }
            snprintf(failure, sizeof failure, "query failed: %.400s.%s", message,
                     strncmp(message, "could not determine data type of parameter", 42) == 0
                         ? " Give the value a type in the SQL, as in ::text."
                         : "");
        }
    }
    free_columns(columns, column_count);
    if (lost) {
        drop_connection();
        festrt_fail(location, "query failed: the connection to the database was lost.");
        return;
    }
    if (failed) {
        festrt_fail(location, failure);
        return;
    }
    festrt_set_changed_rows(context, changed);
}

bool festkit_postgres_encryption(const FestPostgresTarget *target, bool open,
                                 FestPostgresEncryption *encryption, const char **problem)
{
    static char said[160];
    const char *mode = target->sslmode;
    bool local = festkit_postgres_local(target);
    bool system = target->roots != NULL && strcmp(target->roots, "system") == 0;
    *encryption = (FestPostgresEncryption){0, FESTRT_TLS_UNCHECKED, system ? NULL : target->roots};
    if (target->socket) {
        return true; /* a local socket never leaves the machine, and has no encryption */
    }
    if (mode == NULL) {
        /* A server elsewhere is checked in full, as PostgreSQL's strictest
         * mode does, and must be encrypted unless the program was started
         * to allow otherwise. One on this machine is encrypted when it
         * offers to be, and checked when the string names authorities. */
        if (local && target->roots == NULL) {
            encryption->wanted = 1;
        } else {
            encryption->wanted = local || !open ? 2 : 1;
            encryption->check = FESTRT_TLS_HOST;
        }
    } else if (strcmp(mode, "disable") == 0) {
        encryption->wanted = 0;
    } else if (strcmp(mode, "allow") == 0 || strcmp(mode, "prefer") == 0) {
        encryption->wanted = 1;
    } else if (strcmp(mode, "require") == 0) {
        /* With authorities named, `require` checks against them, as it
         * does in PostgreSQL's own client. */
        encryption->wanted = 2;
        encryption->check = target->roots != NULL ? FESTRT_TLS_AUTHORITY : FESTRT_TLS_UNCHECKED;
    } else if (strcmp(mode, "verify-ca") == 0) {
        encryption->wanted = 2;
        encryption->check = FESTRT_TLS_AUTHORITY;
    } else if (strcmp(mode, "verify-full") == 0) {
        encryption->wanted = 2;
        encryption->check = FESTRT_TLS_HOST;
    } else {
        snprintf(said, sizeof said,
                 "sslmode=%.40s is no mode; the modes are disable, allow, prefer, require, "
                 "verify-ca and verify-full",
                 mode);
        *problem = said;
        return false;
    }
    if (system) {
        /* The system's authorities are asked for by name: checked in full. */
        if (encryption->wanted != 2 || encryption->check != FESTRT_TLS_HOST) {
            if (mode != NULL) {
                *problem = "sslrootcert=system goes with sslmode=verify-full";
                return false;
            }
            encryption->wanted = 2;
            encryption->check = FESTRT_TLS_HOST;
        }
    }
    return true;
}

/* Asks the server for an encrypted connection and sets one up. NULL when
 * the connection can go on, encrypted or, where that is allowed, not;
 * otherwise why not, or with `*whole` set, the whole failure in `message`. */
static const char *encrypt(const FestPostgresTarget *target,
                           const FestPostgresEncryption *encryption, bool plain,
                           char *message, size_t size, bool *whole)
{
    static const uint8_t request[8] = {0, 0, 0, 8, 0x04, 0xD2, 0x16, 0x2F}; /* SSLRequest */
    const FestTls *kit = festrt_tls();
    uint8_t answer = 0;
    if (kit == NULL) {
        if (encryption->wanted == 1 && plain) {
            return NULL;
        }
        snprintf(message, size, "this needs the tls kit, which this program was built without.");
        *whole = true;
        return NULL;
    }
    put_bytes(request, sizeof request);
    if (!send_out() || !read_exactly(&answer, 1)) {
        return "the server closed the connection";
    }
    if (answer == 'S') {
        const char *problem = NULL;
        encrypted = kit->begin(descriptor, target->host, encryption->roots, encryption->check,
                               &problem);
        return encrypted != NULL ? NULL : problem;
    }
    if (answer != 'N') {
        return "the server answered with what is no PostgreSQL";
    }
    if (encryption->wanted == 1 && plain) {
        return NULL;
    }
    if (encryption->wanted == 2 && target->sslmode != NULL) {
        snprintf(message, size,
                 "can't connect to PostgreSQL at %.300s: the server doesn't offer an encrypted "
                 "connection, which sslmode=%.20s asks for.",
                 target->host, target->sslmode);
    } else if (encryption->wanted == 2 && target->roots != NULL) {
        snprintf(message, size,
                 "can't connect to PostgreSQL at %.300s: the server doesn't offer an encrypted "
                 "connection, which sslrootcert asks for.",
                 target->host);
    } else {
        snprintf(message, size,
                 "%.300s does not offer an encrypted connection; run with "
                 "--allow-unencrypted-postgres to connect without one.",
                 target->host);
    }
    *whole = true;
    return NULL;
}

void festkit_postgres_connect(const char *string, uint64_t length, int64_t connections,
                              uint32_t location)
{
    static const FestDatabase connected = {close_connection, begin,       add_sql,     add_text,
                                           add_integer,      add_decimal, add_boolean, run};
    char message[900], said[420];
    const char *problem = NULL;
    FestPostgresTarget target;
    festrt_database_set(NULL); /* whatever the program was connected to is closed */
    close_connection();
    let_go_at_exit();
    if (connections < 1 || connections > 1000) {
        snprintf(message, sizeof message,
                 "a pool holds from 1 to 1000 connections, not %lld.", (long long)connections);
        festrt_fail(location, message);
        return;
    }
    if (!festkit_postgres_parse(string, (size_t)length, &target, &problem)) {
        snprintf(message, sizeof message, "can't connect to PostgreSQL: %s.", problem);
        festrt_fail(location, message);
        return;
    }
    bool open = festrt_has_argument("--allow-unencrypted-postgres");
    bool plain = festkit_postgres_local(&target) || open; /* may go without encryption */
    FestPostgresEncryption encryption;
    if (!festkit_postgres_encryption(&target, open, &encryption, &problem)) {
        snprintf(message, sizeof message, "can't connect to PostgreSQL at %.300s: %.420s.",
                 target.host, problem);
        festkit_postgres_target_free(&target);
        festrt_fail(location, message);
        return;
    }
    if (encryption.wanted == 0 && !plain) {
        snprintf(message, sizeof message,
                 "sslmode=disable leaves the connection to %.300s unencrypted; run with "
                 "--allow-unencrypted-postgres to allow that.",
                 target.host);
        festkit_postgres_target_free(&target);
        festrt_fail(location, message);
        return;
    }
    const char *reason = NULL;
    bool whole = false; /* `message` is the whole failure, and not a reason */
    descriptor = open_socket(&target, &reason);
    if (descriptor >= 0) {
        reason = NULL; /* an address that didn't answer, before one that did */
    }
    if (descriptor >= 0 && encryption.wanted != 0) {
        reason = encrypt(&target, &encryption, plain, message, sizeof message, &whole);
    }
    if (descriptor >= 0 && reason == NULL && !whole) {
        reason = sign_in(&target, said, sizeof said);
    }
    if (reason != NULL || whole) {
        if (!whole) {
            snprintf(message, sizeof message, "can't connect to PostgreSQL at %.300s: %.420s.",
                     target.host, reason);
        }
        drop_connection();
        festkit_postgres_target_free(&target);
        festrt_fail(location, message);
        return;
    }
    festkit_postgres_target_free(&target);
    festrt_database_set(&connected);
}
