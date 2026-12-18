#define _POSIX_C_SOURCE 200809L
#include "jobs.h"
#include "scheduler.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

/* Replay never appends. Unknown records have no effect. */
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
