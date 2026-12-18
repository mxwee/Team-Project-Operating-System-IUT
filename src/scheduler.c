#include <stddef.h>
#include "../include/scheduler.h"

static int effective_priority(const job_t *job, time_t now)
{
    long waited = job->submitted_at > 0 && now > job->submitted_at
        ? (long)(now - job->submitted_at) : 0;
    long p = job->priority + waited / 5;
    return p > 9 ? 9 : (int)p;
}

job_t *scheduler_select_next(
    job_t jobs[],
    int max_jobs,
    SchedulingPolicy policy
)
{
    job_t *selected = NULL;
    time_t now = time(NULL);

    if (jobs == NULL || max_jobs <= 0)
        return NULL;

    if (policy != SCHED_FIFO && policy != SCHED_PRIORITY)
        return NULL;

    for (int i = 0; i < max_jobs; i++) {

        // Skip jobs that are not waiting for execution
        if (jobs[i].active != 1 || jobs[i].state != QUEUED)
            continue;

        job_t *current = &jobs[i];

        // Select the first eligible job
        if (selected == NULL) {
            selected = current;
            continue;
        }

        // FIFO scheduling
        if (policy == SCHED_FIFO) {

            if (current->id < selected->id)
                selected = current;

        // Priority scheduling
        } else if (policy == SCHED_PRIORITY) {

            if (effective_priority(current, now) > effective_priority(selected, now)) {
                selected = current;

            } else if (effective_priority(current, now) == effective_priority(selected, now) &&
                       current->id < selected->id) {
                selected = current;
            }
        }
    }

    return selected;
}