#include "check.h"

int check_count = 0;
int check_failures = 0;

int main(void)
{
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
    printf("%d checks, %d failed\n", check_count, check_failures);
    return check_failures == 0 ? 0 : 1;
}
