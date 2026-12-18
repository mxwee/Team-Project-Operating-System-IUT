#define _POSIX_C_SOURCE 200809L
#include "worker_job.h"
#include "../include/protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

/* Agreement with server: HELLO K, RUN id timeout command, CANCEL id,
 * REPORT id byte-count state followed by exactly byte-count output bytes. */
struct slot {
    pthread_t thread;
    atomic_int stop, done;
    int started;
    char id[64], command[MAX_LINE];
    unsigned timeout;
};
static volatile sig_atomic_t shutting_down;


static pthread_mutex_t send_lock = PTHREAD_MUTEX_INITIALIZER;

static int server_fd;


static void on_term(int sig) { (void)sig; shutting_down = 1; }
static int send_all(const void *p, size_t n)
{
    const char *b = p;
    while (n){
        ssize_t sent = send(server_fd, b, n, MSG_NOSIGNAL);
           if (sent < 0 && errno == EINTR) continue;
           if (sent <= 0) return -1;
        b += sent;
        n -= (size_t)sent;
    }
    return 0;
}
static int connect_server(const char *host, const char *port)
{
    struct addrinfo hints = {0}, *addrs, *a;
    int fd = -1;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &addrs)) return -1;
    for (a = addrs; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, a->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(addrs);
    return fd;
}
static void *execute(void *arg)   //I wanna sleep
{
    struct slot *s = arg;
    struct job_result r;
    struct stat st;
    FILE *f;
    char header[256], bytes[4096];
    size_t n;
    int len;
    if (worker_run_job(s->command, s->timeout, &s->stop, &r) < 0) {
        fprintf(stderr, "worker: job %s: %s\n", s->id, strerror(errno));
        atomic_store(&s->done, 1);
        shutdown(server_fd, SHUT_RDWR);
        return NULL;
    }
    f = fopen(r.output_path, "rbe");
    if (!f || fstat(fileno(f), &st) < 0) {
        if (f) fclose(f);
        unlink(r.output_path);
        atomic_store(&s->done, 1);
        shutdown(server_fd, SHUT_RDWR);
        return NULL;
    }
    if (r.kind == JOB_DONE)
        len = snprintf(header, sizeof header, "REPORT %s %lld DONE %d\n", s->id, (long long)st.st_size, r.number);
    else if (r.kind == JOB_TIMEOUT)
        len = snprintf(header, sizeof header, "REPORT %s %lld KILLED TIMEOUT\n", s->id, (long long)st.st_size);
    else if (r.kind == JOB_CANCELLED)
        len = snprintf(header, sizeof header, "REPORT %s %lld CANCELLED\n", s->id, (long long)st.st_size);
    else
        len = snprintf(header, sizeof header, "REPORT %s %lld KILLED SIGNAL %d\n", s->id, (long long)st.st_size, r.number);
    pthread_mutex_lock(&send_lock);
    /* The job is no longer running. A new RUN may arrive as soon as the
       server receives this report, so make the slot joinable first. */
    atomic_store(&s->done, 1);
    int ok = len > 0 && (size_t)len < sizeof header && send_all(header, (size_t)len) == 0;
    if (ok) {
        unsigned long long remaining = (unsigned long long)st.st_size;
        while (remaining) {
            size_t want = remaining < sizeof bytes ? (size_t)remaining : sizeof bytes;
            n = fread(bytes, 1, want, f);
            if (!n || send_all(bytes, n)) { ok = 0; break; }
            remaining -= n;
        }
    }
    if (!ok) shutdown(server_fd, SHUT_RDWR);
    pthread_mutex_unlock(&send_lock);
    fclose(f);
    unlink(r.output_path);
    atomic_store(&s->done, 1);
    return NULL;
}
static int read_line(char *line, size_t cap)
{
    size_t n = 0;
    for (;;) {
        fd_set fds;
        struct timeval tv = {0, 100000};
        char ch;
        int ready;
        if (shutting_down) return -1;
        FD_ZERO(&fds);
        FD_SET(server_fd, &fds);
        ready = select(server_fd + 1, &fds, NULL, NULL, &tv);
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0 || recv(server_fd, &ch, 1, 0) != 1) return -1;
        if (ch == '\n') { line[n] = '\0'; return 0; }
        if (n + 1 == cap) return -1;
        line[n++] = ch;
    }
}
int main(int argc, char **argv)
{
    struct sigaction action = {0};
    struct timeval send_timeout = {0, 200000};
    struct slot *slots;
    char line[MAX_LINE], hello[64], *end;
    unsigned long k = 1;
    if (argc != 3 && argc != 4) {
        fprintf(stderr, "usage: ./worker <server-host> <server-port> [K]\n");
        return 2;
    }
    if (argc == 4) {
        errno = 0;
        k = strtoul(argv[3], &end, 10);
        if (errno || *end || k < 1 || k > 128) {
            fprintf(stderr, "worker: K must be 1..128\n");
            return 2;
        }
    }
    slots = calloc(k, sizeof *slots);
    if (!slots) return 1;
    for (size_t i = 0; i < k; i++) { atomic_init(&slots[i].stop, STOP_NONE); atomic_init(&slots[i].done, 0); }
    action.sa_handler = on_term;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    server_fd = connect_server(argv[1], argv[2]);
    if (server_fd < 0) { perror("worker: connect"); free(slots); return 1; }
    setsockopt(server_fd, SOL_SOCKET, SO_SNDTIMEO, &send_timeout, sizeof send_timeout);
    snprintf(hello, sizeof hello, "HELLO %lu\n", k);
    if (send_all(hello, strlen(hello)) < 0) {
        close(server_fd); free(slots); return 1;
    }
    printf("worker: connected to %s:%s, K=%lu\n", argv[1], argv[2], k);
    fflush(stdout);
    while (!shutting_down && read_line(line, sizeof line) == 0) {
        if (strncmp(line, "RUN ", 4) == 0) {
            char id[64];
            unsigned timeout;
            int offset = 0;
            size_t i;
            if (sscanf(line, "RUN %63s %u %n", id, &timeout, &offset) != 2 ||
                offset == 0 || timeout == 0 || !line[offset] || strchr(id, '\r')) {
                fprintf(stderr, "worker: invalid RUN\n");
                continue;
            }
            for (i = 0; i < k; i++) {
                if (slots[i].started && atomic_load(&slots[i].done)) {
                    pthread_join(slots[i].thread, NULL);
                    slots[i].started = 0;
                }
                if (!slots[i].started) break;
            }
            if (i == k) { fprintf(stderr, "worker: capacity reached\n"); shutdown(server_fd, SHUT_RDWR); break; }
            struct slot *s = &slots[i];
            snprintf(s->id, sizeof s->id, "%s", id);
            snprintf(s->command, sizeof s->command, "%s", line + offset);
            s->timeout = timeout;
            atomic_store(&s->stop, STOP_NONE);
            atomic_store(&s->done, 0);
            if (pthread_create(&s->thread, NULL, execute, s) == 0) s->started = 1;
            else { fprintf(stderr, "worker: thread failed\n"); shutdown(server_fd, SHUT_RDWR); }
        } else if (strncmp(line, "CANCEL ", 7) == 0) {
            for (size_t i = 0; i < k; i++)
                if (slots[i].started && !atomic_load(&slots[i].done) &&
                    strcmp(slots[i].id, line + 7) == 0)
                    atomic_store(&slots[i].stop, STOP_CANCEL);
        } else fprintf(stderr, "worker: unexpected message: %s\n", line);
    }
               for (size_t i = 0; i < k; i++)
        if (slots[i].started && !atomic_load(&slots[i].done))
            atomic_store(&slots[i].stop, STOP_SHUTDOWN);
              for (size_t i = 0; i < k; i++)
        if (slots[i].started) pthread_join(slots[i].thread, NULL);
    close(server_fd);
    free(slots);
    return 0;
}
