#include <stdio.h>
#include <string.h>

#include "certs.h"
#include "check.h"

int check_count = 0;
int check_failures = 0;

/* With `--write-certificates <folder>`, writes the tests' certificates
 * there and runs nothing: scripts/test.sh asks for them before it starts
 * the servers the tests talk to. */
int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--write-certificates") == 0) {
        if (!certs_write(argv[2])) {
            fprintf(stderr, "can't write the tests' certificates into %s.\n", argv[2]);
            return 1;
        }
        return 0;
    }
    test_lexer();
    test_registry();
    test_blocks();
    test_flow();
    test_first_word();
    test_variables();
    test_types();
    test_phase1();
    test_phase2();
    test_fnb_load();
    test_runtime();
    test_reverse();
    test_contexts();
    test_http();
    test_groups();
    test_things();
    test_json();
    test_sqlite();
    test_attempts();
    test_postgres();
    test_random();
    test_tls();
    test_request();
    printf("%d checks, %d failed\n", check_count, check_failures);
    return check_failures == 0 ? 0 : 1;
}
