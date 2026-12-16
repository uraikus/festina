/* The same program as lines.fest, as a C programmer would write it. */
#include <stdio.h>

int main(void)
{
    for (long long i = 0; i < 5000000; i++) {
        printf("%lld\n", i);
    }
    return 0;
}
