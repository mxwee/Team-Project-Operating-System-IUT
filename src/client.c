/* client.c - basic job submission and status client
 *
 * Usage:
 *   ./client <host> <port> submit "<command>" <timeout>
 *   ./client <host> <port> status <id>
 *   ./client <host> <port> cancel <id>
 *   ./client <host> <port> fetch <id>
 */

#define _POSIX_C_SOURCE 200112L // so the code compiles on the lab machines
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netdb.h>
#include <errno.h>
#include <limits.h>

#include "../include/protocol.h"

//// read one line from the server
static int read_line(int fd, char *buf, size_t size)
{
    size_t i = 0;
    char c;

    while (i < size - 1) {
        ssize_t n = read(fd, &c, 1);

        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }

        if (n == 0) return -1;
        if (c == '\n') break;

        buf[i++] = c;
    }

    buf[i] = '\0';
    return (int)i;
}

//// send the complete request
static int write_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);

        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }

        if (n == 0) return -1;

        buf += n;
        len -= (size_t)n;
    }

    return 0;
}

//// connect to the server using its hostname and port
static int connect_server(const char *host, const char *port)
{
    struct addrinfo hints, *res, *p;
    int fd = -1;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0)
        return -1;

    for (p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);

        if (fd < 0) continue;

        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0)
            break;

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

//// convert a string to a positive integer
static int parse_positive_int(const char *str, int *value)
{
    char *end;
    long number;

    if (str == NULL || *str == '\0')
        return -1;

    errno = 0;
    number = strtol(str, &end, 10);

    if (errno == ERANGE || *end != '\0' ||
        number < 1 || number > INT_MAX)
        return -1;

    *value = (int)number;
    return 0;
}

int main(int argc, char *argv[])
{
    char buf[MAX_LINE];
    int len;
    int id;

    if (argc < 5) {
        fprintf(stderr, "Usage: %s <host> <port> submit \"<command>\" <timeout>\n", argv[0]);
        fprintf(stderr, "       %s <host> <port> status <id>\n", argv[0]);
        fprintf(stderr, "       %s <host> <port> cancel <id>\n", argv[0]);
        fprintf(stderr, "       %s <host> <port> fetch <id>\n", argv[0]);
        return EXIT_BAD;
    }

    const char *host = argv[1];
    const char *port = argv[2];
    const char *action = argv[3];

    // prepare a SUBMIT request
    if (strcmp(action, "submit") == 0) {
        if (argc != 6) {
            fprintf(stderr, "client: invalid submit arguments\n");
            return EXIT_BAD;
        }

        int timeout;

        if (parse_positive_int(argv[5], &timeout) < 0) {
            fprintf(stderr, "client: invalid timeout\n");
            return EXIT_BAD;
        }

        len = snprintf(buf, sizeof buf,
                       "SUBMIT %d 0 %s\n", timeout, argv[4]);

    // prepare a STATUS, CANCEL, FETCH request
    } else if (strcmp(action, "status") == 0 || strcmp(action, "cancel") == 0 || strcmp(action, "fetch") == 0) {
        if (argc != 5) {
            fprintf(stderr, "client: invalid arguments\n");
            return EXIT_BAD;
        }

        if (parse_positive_int(argv[4], &id) < 0) {
            fprintf(stderr, "client: job ID must be positive integer\n");
            return EXIT_BAD;
        }

        if (strcmp(action, "status") == 0) 
            len = snprintf(buf, sizeof buf, "STATUS %s\n", argv[4]);
        else if (strcmp(action, "cancel") == 0)
            len = snprintf(buf, sizeof buf, "CANCEL %s\n", argv[4]);
        else if (strcmp(action, "fetch") == 0)
            len = snprintf(buf, sizeof buf, "FETCH %s\n", argv[4]);

    } else {
        fprintf(stderr, "client: unknown command\n");
        return EXIT_BAD;
    }

    if (len < 0 || (size_t)len >= sizeof buf) {
        fprintf(stderr, "client: request too long\n");
        return EXIT_BAD;
    }

    // establish connection with the server
    int fd = connect_server(host, port);

    if (fd < 0) {
        fprintf(stderr, "client: cannot connect to server\n");
        return EXIT_NO_CONNECT;
    }

    // send request and wait for response
    if (write_all(fd, buf, (size_t)len) < 0) {
        fprintf(stderr, "client: failed to send request\n");
        close(fd);
        return EXIT_BAD;
    }

    if (read_line(fd, buf, sizeof buf) < 0) {
        fprintf(stderr, "client: failed to receive response\n");
        close(fd);
        return EXIT_BAD;
    }

    close(fd);

    // separate response type from its message
    char *rest = strchr(buf, ' ');

    if (rest != NULL)
        *rest++ = '\0';
    else
        rest = buf + strlen(buf);

    if (strcmp(buf, REPLY_OK) == 0) {
        printf("%s\n", rest);
        return EXIT_OK;
    }

    if (strcmp(buf, REPLY_UNKNOWN) == 0) {
        printf("%s UNKNOWN\n", rest);
        return EXIT_UNKNOWN_ID;
    }

    if (strcmp(buf, REPLY_ERR) == 0) {
        fprintf(stderr, "client: %s\n", rest);
        return EXIT_BAD;
    }

    fprintf(stderr, "client: unexpected server response\n");
    return EXIT_BAD;
}