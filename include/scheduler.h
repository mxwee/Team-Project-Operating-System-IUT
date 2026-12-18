#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "job.h"

typedef enum {
    SCHED_FIFO,
    SCHED_PRIORITY
} SchedulingPolicy;

job_t *scheduler_select_next(
    job_t jobs[],
    int max_jobs,
    SchedulingPolicy policy
);

#endif