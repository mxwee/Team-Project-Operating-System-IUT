#define _POSIX_C_SOURCE 200809L
#include "jobs.h"
#include "scheduler.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "journal.h"
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

static job_t *jobs;
static int count, capacity, log_fd;

job_t *jobs_next(void)
{
    return scheduler_select_next(jobs, count, SCHED_PRIORITY);
}

job_t *jobs_find(const char *id)
{
    int n;
    char extra;
    if (sscanf(id, "T09-%9d%c", &n, &extra) != 1 || n < 1 || n > count)
        return NULL;
    char expected[32];
    snprintf(expected, sizeof expected, "T09-%d", n);
    return strcmp(id, expected) == 0 ? &jobs[n - 1] : NULL;
}

static int final_state(const char *s)
{
    unsigned n;
    char extra;
    return !strcmp(s, "CANCELLED") || !strcmp(s, "KILLED TIMEOUT") ||
        (sscanf(s, "DONE %3u%c", &n, &extra) == 1 && n <= 255) ||
        (sscanf(s, "KILLED SIGNAL %3u%c", &n, &extra) == 1 && n > 0 && n < 128);
}

static job_t *apply(const char *line)
{
    char id[32];
    int pos = 0, timeout, priority;
    char expected[32];
    snprintf(expected, sizeof expected, "T09-%d", count + 1);
    if (sscanf(line, "SUBMIT %31s %9d %1d%n", id, &timeout, &priority, &pos) == 3 &&
        line[pos] == ' ' && line[pos+1] && timeout > 0 && priority >= 0 &&
        !strcmp(id, expected)) {
        if (count == capacity) {
            capacity = capacity ? capacity * 2 : 32;
            job_t *p = realloc(jobs, (size_t)capacity * sizeof *jobs);
            if (!p) abort();
            jobs = p;
        }
        job_t *j = &jobs[count++];
        *j = (job_t){.id = count, .timeout = timeout, .priority = priority,
                     .active = 1, .state = QUEUED, .worker = -1, .submitted_at = time(NULL)};
        strcpy(j->command, line + pos + 1);
        strcpy(j->result, "QUEUED");
        return j;
    }
    pos = 0;
    if (sscanf(line, "STATE %31s %n", id, &pos) != 1 || !pos) return NULL;
    job_t *j = jobs_find(id);
    const char *s = line + pos;
    if (!j || final_state(j->result)) return NULL;
    if (!strcmp(s, "RUNNING")) j->state = RUNNING;
    else if (!strcmp(s, "QUEUED")) j->state = QUEUED;
    else if (!final_state(s)) return NULL;
    else if (!strcmp(s, "CANCELLED")) j->state = CANCELLED;
    else if (!strncmp(s, "DONE ", 5)) j->state = DONE;
    else j->state = KILLED;
    strcpy(j->result, s);
    j->worker = -1;
    return j;
}

static job_t *commit(const char *line)
{
    if (journal_append(log_fd, line) < 0) {
        perror("jobs.log");
        _exit(1);
    }
    job_t *j = apply(line);
    if (!j) abort();
    return j;
}

static void change(job_t *j, const char *state)
{
    char line[96];
    snprintf(line, sizeof line, "STATE T09-%d %s", j->id, state);
    commit(line);
}

int jobs_open(void)
{
    if (mkdir("out", 0755) && errno != EEXIST) return -1;
    log_fd = journal_open("jobs.log");
    if (log_fd < 0) return -1;
    int fd = journal_read_open("jobs.log");
    if (fd < 0) return -1;
    char line[JOURNAL_LINE];
    while (journal_next(fd, line, sizeof line)) apply(line);
    off_t end = lseek(fd, 0, SEEK_CUR);
    journal_read_close(fd);
    if (end < 0 || end != lseek(log_fd, 0, SEEK_END)) return -1;
    for (int i = 0; i < count; i++)
        if (jobs[i].state == RUNNING) change(&jobs[i], "QUEUED");
    return 0;
}

job_t *jobs_submit(int timeout, int priority, const char *command)
{
    char line[JOURNAL_LINE];
    if (!*command || strchr(command, '\n') || timeout < 1 || timeout > 999999999 ||
        priority < 0 || priority > 9 || count >= 999999999) return NULL;
    int n = snprintf(line, sizeof line, "SUBMIT T09-%d %d %d %s",
                     count + 1, timeout, priority, command);
    return n > 0 && n < JOURNAL_LINE ? commit(line) : NULL;
}

void jobs_assign(job_t *j, int worker)
{
    change(j, "RUNNING");
    j->worker = worker;
}

void jobs_disconnect(int worker)
{
    for (int i = 0; i < count; i++)
        if (jobs[i].worker == worker) change(&jobs[i], "QUEUED");
}

FILE *jobs_output(const char *id)
{
    char path[64];
    snprintf(path, sizeof path, "out/%s", id);
    return fopen(path, "rb");
}

int jobs_finish(job_t *j, const char *result, FILE *output)
{
    if (!final_state(result) || final_state(j->result)) return -1;
    char path[64], buf[8192];
    snprintf(path, sizeof path, "out/T09-%d", j->id);
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int failed = 0;
    if (output) {
        if (fseek(output, 0, SEEK_SET)) failed = 1;
        size_t n;
        while (!failed && (n = fread(buf, 1, sizeof buf, output)))
            if (fwrite(buf, 1, n, f) != n) failed = 1;
        if (ferror(output)) failed = 1;
    }
    if (fflush(f) || fsync(fileno(f))) failed = 1;
    if (fclose(f) || failed) return -1;
    change(j, result);
    return 0;
}
