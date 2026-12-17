#include <stddef.h>
#include "../include/scheduler.h"

job_t *scheduler_select_next(
    job_t jobs[],
    int max_jobs,
    SchedulingPolicy policy
)
{
    job_t *selected = NULL;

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

            if (current->priority > selected->priority) {
                selected = current;

            } else if (current->priority == selected->priority &&
                       current->id < selected->id) {
                selected = current;
            }
        }
    }

    return selected;
}