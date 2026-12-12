/* The same program as collatz.fest, as a C programmer would write it. */
#include <stdio.h>

int main(void)
{
    long long limit = 3000000, total = 0, longest = 0;
    for (long long n = 1; n <= limit; n++) {
        long long x = n, steps = 0;
        while (x > 1) {
            long long half = x / 2;
            if (half * 2 == x) {
                x = half;
            } else {
                x = x * 3 + 1;
            }
            steps++;
        }
        total += steps;
        if (steps > longest) {
            longest = steps;
        }
    }
    printf("%lld\n%lld\n", total, longest);
    return 0;
}
