/* A client for the served cases in tests/cases/serve: it sends bytes to a
 * port on this machine exactly as written and prints what comes back, so
 * the tests need no outside tool.
 *
 *   http-client <port> wait            wait until the port takes connections
 *   http-client <port> <file>          one exchange per line of the file
 *
 * A line holds the bytes to send, with \r, \n and \\ written out. Before
 * them may come `slow:` to send a few bytes at a time, or `many <n>:` to
 * send on <n> connections at once and print how many gave the answer the
 * first one gave. A line that starts with # is skipped. After each
 * exchange the response is printed without its date and without carriage
 * returns, then a line `--`. */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static int connect_to(int port)
{
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int descriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (descriptor < 0) {
        return -1;
    }
    struct timeval limit = {20, 0}; /* a server that never answers fails the test */
    (void)setsockopt(descriptor, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    if (connect(descriptor, (struct sockaddr *)&address, sizeof address) != 0) {
        close(descriptor);
        return -1;
    }
    return descriptor;
}

static void pause_briefly(void)
{
    struct timespec wait = {0, 2000000};
    nanosleep(&wait, NULL);
}

static void send_all(int descriptor, const char *bytes, size_t length, int slow)
{
    size_t step = slow ? 3 : length;
    for (size_t sent = 0; sent < length;) {
        size_t now = length - sent < step ? length - sent : step;
        ssize_t wrote = send(descriptor, bytes + sent, now, MSG_NOSIGNAL);
        if (wrote <= 0) {
            return;
        }
        sent += (size_t)wrote;
        if (slow) {
            pause_briefly();
        }
    }
}

/* Reads until the server closes, into a new string. */
static char *read_all(int descriptor, size_t *length)
{
    size_t capacity = 4096;
    char *text = malloc(capacity);
    *length = 0;
    while (text != NULL) {
        if (capacity - *length < 2048) {
            capacity *= 2;
            char *grown = realloc(text, capacity);
            if (grown == NULL) {
                break;
            }
            text = grown;
        }
        ssize_t got = recv(descriptor, text + *length, capacity - *length - 1, 0);
        if (got <= 0) {
            break;
        }
        *length += (size_t)got;
    }
    if (text != NULL) {
        text[*length] = '\0';
    }
    return text;
}

/* Prints a response without carriage returns and without its date lines. */
static void print_response(const char *text, size_t length)
{
    size_t line = 0;
    for (size_t i = 0; i <= length; i++) {
        if (i == length || text[i] == '\n') {
            if (!(i - line >= 5 && memcmp(text + line, "date:", 5) == 0)) {
                for (size_t k = line; k < i; k++) {
                    if (text[k] != '\r') {
                        putchar(text[k]);
                    }
                }
                if (i < length || i > line) {
                    putchar('\n');
                }
            }
            line = i + 1;
        }
    }
    printf("--\n");
}

/* Turns \r, \n and \\ into the bytes they stand for, in place. */
static size_t unescape(char *text)
{
    size_t made = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\\' && text[i + 1] != '\0') {
            i++;
            text[made++] = text[i] == 'r' ? '\r' : text[i] == 'n' ? '\n' : text[i];
        } else {
            text[made++] = text[i];
        }
    }
    return made;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: http-client <port> wait | <file>\n");
        return 2;
    }
    int port = atoi(argv[1]);
    if (strcmp(argv[2], "wait") == 0) {
        for (int tries = 0; tries < 2500; tries++) {
            int descriptor = connect_to(port);
            if (descriptor >= 0) {
                close(descriptor);
                return 0;
            }
            pause_briefly();
            pause_briefly();
        }
        return 1;
    }
    FILE *file = fopen(argv[2], "r");
    if (file == NULL) {
        fprintf(stderr, "http-client: can't read %s\n", argv[2]);
        return 2;
    }
    static char line[70000];
    while (fgets(line, sizeof line, file) != NULL) {
        size_t size = strlen(line);
        if (size > 0 && line[size - 1] == '\n') {
            line[size - 1] = '\0';
        }
        if (line[0] == '#' || line[0] == '\0') {
            continue;
        }
        char *bytes = line;
        int slow = 0, many = 1;
        if (strncmp(bytes, "slow:", 5) == 0) {
            slow = 1;
            bytes += 5;
        } else if (strncmp(bytes, "many ", 5) == 0) {
            many = atoi(bytes + 5);
            bytes = strchr(bytes, ':');
            if (bytes == NULL || many < 1 || many > 4000) {
                fprintf(stderr, "http-client: bad line\n");
                return 2;
            }
            bytes++;
        }
        size_t length = unescape(bytes);
        if (many == 1) {
            int descriptor = connect_to(port);
            if (descriptor < 0) {
                printf("no connection\n--\n");
                continue;
            }
            send_all(descriptor, bytes, length, slow);
            shutdown(descriptor, SHUT_WR);
            size_t got;
            char *response = read_all(descriptor, &got);
            close(descriptor);
            if (response != NULL) {
                print_response(response, got);
            }
            free(response);
            continue;
        }
        /* Every connection is opened and written to before any is read. */
        int *descriptors = malloc((size_t)many * sizeof *descriptors);
        if (descriptors == NULL) {
            return 2;
        }
        for (int i = 0; i < many; i++) {
            descriptors[i] = connect_to(port);
            if (descriptors[i] >= 0) {
                send_all(descriptors[i], bytes, length, 0);
                shutdown(descriptors[i], SHUT_WR);
            }
        }
        char *first = NULL;
        size_t first_length = 0;
        int same = 0;
        for (int i = 0; i < many; i++) {
            if (descriptors[i] < 0) {
                continue;
            }
            size_t got;
            char *response = read_all(descriptors[i], &got);
            close(descriptors[i]);
            if (response == NULL) {
                continue;
            }
            /* Compare from the blank line on: the body, not the date. */
            const char *body = strstr(response, "\r\n\r\n");
            if (first == NULL) {
                first = response;
                first_length = got;
                same++;
                continue;
            }
            const char *first_body = strstr(first, "\r\n\r\n");
            if (body != NULL && first_body != NULL && strcmp(body, first_body) == 0) {
                same++;
            }
            free(response);
        }
        if (first != NULL) {
            print_response(first, first_length);
        }
        printf("%d of %d connections got that answer\n--\n", same, many);
        free(first);
        free(descriptors);
    }
    fclose(file);
    return 0;
}
