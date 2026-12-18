/* Single event loop: the job table and journal have one writer. */
#define _POSIX_C_SOURCE 200809L
#include "jobs.h"
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define MAX_PEERS 256

typedef struct {
    int fd, k, busy;                  /* k > 0 identifies a worker */
    char line[MAX_LINE];
    size_t length;
    FILE *output;                    /* incoming REPORT body */
    unsigned long long remaining;
    char report_id[64], result[64];
    char cancelling[64];             /* client waiting for the worker's report */
} peer_t;

static peer_t peers[MAX_PEERS];
static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig; stopping = 1; }

static int send_all(int fd, const void *data, size_t n)
{
    const char *p = data;
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR && !stopping) continue;
        if (w <= 0 || stopping) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static void reset_peer(peer_t *p)
{
    if (p->output) fclose(p->output);
    if (p->fd >= 0) close(p->fd);
    memset(p, 0, sizeof *p);
    p->fd = -1;
}

static void reply(peer_t *p, const char *kind, const char *text)
{
    char msg[MAX_LINE + 80];
    int n = snprintf(msg, sizeof msg, "%s %s\n", kind, text);
    if (n > 0 && (size_t)n < sizeof msg) send_all(p->fd, msg, (size_t)n);
    reset_peer(p);
}

static void response_state(peer_t *p, const char *id, const char *state, const char *kind)
{
    char text[160];
    snprintf(text, sizeof text, "%s %s", id, state);
    reply(p, kind, text);
}

static void resolve_cancels(void)
{
    for (int i = 0; i < MAX_PEERS; ++i) {
        peer_t *p = &peers[i];
        if (p->fd < 0 || !p->cancelling[0]) continue;
        job_t *j = jobs_find(p->cancelling);
        if (!j) { reply(p, "ERR", "job missing"); continue; }
        if (j->state == RUNNING) continue;
        if (j->state == QUEUED && jobs_finish(j, "CANCELLED", NULL)) {
            reply(p, "ERR", "cannot cancel job"); continue;
        }
        if (j->state == CANCELLED) response_state(p, p->cancelling, "CANCELLED", "OK");
        else response_state(p, p->cancelling, "ALREADY FINISHED", "FAIL");
    }
}

static void disconnect(peer_t *p)
{
    if (p->k) jobs_disconnect(p->fd);
    reset_peer(p);
    resolve_cancels();
}

static int finish_report(peer_t *p)
{
    job_t *j = jobs_find(p->report_id);
    if (!j || j->state != RUNNING || j->worker != p->fd ||
        jobs_finish(j, p->result, p->output) < 0) return -1;
    printf("job %s finished: %s\n", p->report_id, p->result);
    fclose(p->output);
    p->output = NULL;
    --p->busy;
    resolve_cancels();
    return 0;
}

static int worker_message(peer_t *p, const char *line)
{
    int pos = 0;
    char id[64];
    unsigned long long n;
    if (sscanf(line, "REPORT %63s %llu %n", id, &n, &pos) != 2 ||
        !pos || !line[pos] || strlen(line + pos) >= sizeof p->result || p->busy < 1)
        return -1;
    job_t *j = jobs_find(id);
    if (!j || j->state != RUNNING || j->worker != p->fd) return -1;
    p->output = tmpfile();
    if (!p->output) return -1;
    strcpy(p->report_id, id);
    strcpy(p->result, line + pos);
    p->remaining = n;
    return n == 0 ? finish_report(p) : 0;
}

static void fetch(peer_t *p, const char *id)
{
    FILE *f = jobs_output(id);
    struct stat st;
    if (!f || fstat(fileno(f), &st)) {
        if (f) fclose(f);
        reply(p, "ERR", "cannot open output");
        return;
    }
    char msg[80], buf[8192];
    int n = snprintf(msg, sizeof msg, "OUTPUT %lld\n", (long long)st.st_size);
    if (!send_all(p->fd, msg, (size_t)n)) {
        size_t bytes;
        while ((bytes = fread(buf, 1, sizeof buf, f)) > 0)
            if (send_all(p->fd, buf, bytes)) break;
    }
    fclose(f);
    reset_peer(p);
}

static void client_message(peer_t *p, const char *line)
{
    int k, timeout, priority, off = 0;
    char extra, op[16], id[64];
    if (sscanf(line, "HELLO %d %c", &k, &extra) == 1 && k >= 1 && k <= 128) {
        p->k = k;
        printf("worker connected, K=%d\n", k);
        return;
    }
    if (!strncmp(line, "SUBMIT ", 7)) {
        if (sscanf(line, "SUBMIT %9d %1d %n", &timeout, &priority, &off) != 2 ||
            !off || !line[off]) { reply(p, "ERR", "invalid submit"); return; }
        job_t *j = jobs_submit(timeout, priority, line + off);
        if (!j) { reply(p, "ERR", "invalid submit"); return; }
        snprintf(id, sizeof id, "T09-%d", j->id);
        printf("job %s accepted\n", id);
        reply(p, "OK", id);
        return;
    }
    if (sscanf(line, "%15s %63s %c", op, id, &extra) != 2 ||
        (strcmp(op, "STATUS") && strcmp(op, "CANCEL") && strcmp(op, "FETCH"))) {
        reply(p, "ERR", "invalid request"); return;
    }
    job_t *j = jobs_find(id);
    if (!j) { reply(p, "UNKNOWN", id); return; }
    if (!strcmp(op, "STATUS")) { response_state(p, id, j->result, "OK"); return; }
    if (!strcmp(op, "FETCH")) {
        if (j->state == QUEUED || j->state == RUNNING)
            response_state(p, id, "NOT FINISHED", "NOT_FINISHED");
        else fetch(p, id);
        return;
    }
    if (j->state == QUEUED) {
        if (jobs_finish(j, "CANCELLED", NULL)) reply(p, "ERR", "cannot cancel job");
        else response_state(p, id, "CANCELLED", "OK");
    } else if (j->state == RUNNING) {
        char msg[96];
        int n = snprintf(msg, sizeof msg, "CANCEL %s\n", id);
        strcpy(p->cancelling, id);
        for (int i = 0; i < MAX_PEERS; ++i) {
            if (peers[i].fd != j->worker) continue;
            if (send_all(j->worker, msg, (size_t)n)) disconnect(&peers[i]);
            return;
        }
        reply(p, "ERR", "worker missing");
    } else response_state(p, id, "ALREADY FINISHED", "FAIL");
}

static int consume(peer_t *p, const char *buf, size_t n)
{
    size_t i = 0;
    while (i < n && p->fd >= 0) {
        if (p->output) {
            size_t take = n - i;
            if (p->remaining < take) take = (size_t)p->remaining;
            if (fwrite(buf + i, 1, take, p->output) != take) return -1;
            p->remaining -= take;
            i += take;
            if (!p->remaining && finish_report(p)) return -1;
        } else {
            char c = buf[i++];
            if (c == '\n') {
                p->line[p->length] = '\0';
                p->length = 0;
                if (p->k) { if (worker_message(p, p->line)) return -1; }
                else if (!p->cancelling[0]) client_message(p, p->line);
                else return -1;
            } else {
                if (p->length >= sizeof p->line - 1 || c == '\0') return -1;
                p->line[p->length++] = c;
            }
        }
    }
    return 0;
}

static void dispatch(void)
{
    for (int i = 0; i < MAX_PEERS; ++i) {
        peer_t *p = &peers[i];
        while (p->fd >= 0 && p->busy < p->k && !stopping) {
            job_t *j = jobs_next();
            if (!j) return;
            char line[MAX_LINE];
            int n = snprintf(line, sizeof line, "RUN T09-%d %d %s\n", j->id, j->timeout, j->command);
            if (n < 0 || (size_t)n >= sizeof line) {
                fprintf(stderr, "job command too long\n");
                if (jobs_finish(j, "DONE 127", NULL)) return;
                continue;
            }
            jobs_assign(j, p->fd);
            ++p->busy;
            if (send_all(p->fd, line, (size_t)n)) { disconnect(p); break; }
            printf("job T09-%d sent (priority=%d)\n", j->id, j->priority);
        }
    }
}

static int listen_on(const char *port)
{
    struct addrinfo hints = {0}, *res, *a;
    int fd = -1, yes = 1;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    if (getaddrinfo(NULL, port, &hints, &res)) return -1;
    for (a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
        if (!bind(fd, a->ai_addr, a->ai_addrlen) && !listen(fd, MAX_PEERS)) break;
        close(fd); fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: ./server <port>\n"); return 4; }
    int listener = listen_on(argv[1]);
    if (listener < 0) { perror("server: listen"); return 1; }
    if (jobs_open()) { perror("server: jobs_open"); close(listener); return 1; }
    struct sigaction sa = {0};
    sa.sa_handler = stop;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (int i = 0; i < MAX_PEERS; ++i) peers[i].fd = -1;
    printf("server: listening on port %s\n", argv[1]);
    while (!stopping) {
        struct pollfd pfds[MAX_PEERS + 1];
        pfds[0] = (struct pollfd){listener, POLLIN, 0};
        for (int i = 0; i < MAX_PEERS; ++i) pfds[i+1] = (struct pollfd){peers[i].fd, POLLIN, 0};
        int n = poll(pfds, MAX_PEERS + 1, 100);
        if (n < 0) { if (errno == EINTR) continue; perror("poll"); break; }
        if (pfds[0].revents & POLLIN) {
            int fd = accept(listener, NULL, NULL);
            if (fd >= 0) {
                int i;
                for (i = 0; i < MAX_PEERS && peers[i].fd >= 0; ++i) {}
                if (i == MAX_PEERS) close(fd);
                else {
                    struct timeval tv = {0, 250000};
                    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
                    peers[i].fd = fd;
                }
            }
        }
        for (int i = 0; i < MAX_PEERS && !stopping; ++i) {
            peer_t *p = &peers[i];
            if (p->fd < 0 || pfds[i+1].fd != p->fd || !pfds[i+1].revents) continue;
            if (pfds[i+1].revents & POLLIN) {
                char buf[8192];
                ssize_t got = recv(p->fd, buf, sizeof buf, 0);
                if (got <= 0 || consume(p, buf, (size_t)got)) {
                    if (p->fd >= 0) disconnect(p);
                }
            } else disconnect(p);
        }
        dispatch();
    }
    for (int i = 0; i < MAX_PEERS; ++i) if (peers[i].fd >= 0) reset_peer(&peers[i]);
    close(listener);
    puts("server: shutting down");
    return 0;
}
