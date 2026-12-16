/* A minimal test harness: no framework, so no dependency. */
#ifndef FESTINA_CHECK_H
#define FESTINA_CHECK_H

#include <stdio.h>
#include <string.h>

extern int check_count;
extern int check_failures;

#define CHECK(condition)                                                              \
    do {                                                                              \
        check_count++;                                                                \
        if (!(condition)) {                                                           \
            check_failures++;                                                         \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__,          \
                    #condition);                                                      \
        }                                                                             \
    } while (0)

#define CHECK_STR(actual, expected)                                                   \
    do {                                                                              \
        const char *check_a_ = (actual);                                              \
        const char *check_e_ = (expected);                                            \
        check_count++;                                                                \
        if (check_a_ == NULL || check_e_ == NULL ? check_a_ != check_e_               \
                                                 : strcmp(check_a_, check_e_) != 0) { \
            check_failures++;                                                         \
            fprintf(stderr, "%s:%d: expected \"%s\"\n%*s     got \"%s\"\n", __FILE__,  \
                    __LINE__, check_e_ ? check_e_ : "(null)",                         \
                    (int)strlen(__FILE__) + 4, "", check_a_ ? check_a_ : "(null)");   \
        }                                                                             \
    } while (0)

void test_lexer(void);
void test_registry(void);
void test_first_word(void);
void test_variables(void);
void test_types(void);
void test_phase1(void);
void test_phase2(void);
void test_fnb_load(void);
void test_runtime(void);
void test_flow(void);
void test_reverse(void);
void test_blocks(void);
void test_contexts(void);
void test_http(void);
void test_groups(void);
void test_things(void);
void test_json(void);
void test_sqlite(void);
void test_attempts(void);
void test_postgres(void);
void test_random(void);
void test_tls(void);
void test_request(void);

#endif
