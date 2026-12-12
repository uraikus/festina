/* The same program as pi.fest, as a C programmer would write it. */
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    long long terms = 300000000;
    double sum = 0, sign = 1, bottom = 1;
    for (long long i = 0; i < terms; i++) {
        sum += sign / bottom;
        sign *= -1;
        bottom += 2;
    }
    sum *= 4;
    /* Festina prints the fewest digits that read back as the same number. */
    char text[32];
    for (int digits = 1; digits <= 17; digits++) {
        snprintf(text, sizeof text, "%.*g", digits, sum);
        if (strtod(text, NULL) == sum) {
            break;
        }
    }
    puts(text);
    return 0;
}
