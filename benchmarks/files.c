/* The same program as files.fest, as a C programmer would write it, with
 * the C library's buffered files. */
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    FILE *out = fopen("bench_files.txt", "wb");
    if (out == NULL) {
        return 1;
    }
    for (long long i = 0; i < 1000000; i++) {
        fprintf(out, "%lld", i);
    }
    fclose(out);
    FILE *in = fopen("bench_files.txt", "rb");
    if (in == NULL) {
        return 1;
    }
    fseek(in, 0, SEEK_END);
    long size = ftell(in);
    rewind(in);
    char *back = malloc((size_t)size + 1);
    if (back == NULL || fread(back, 1, (size_t)size, in) != (size_t)size) {
        return 1;
    }
    fclose(in);
    if (size > 1 && back[0] == '0') {
        puts("written and read");
    }
    free(back);
    return 0;
}
