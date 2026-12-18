#ifndef JOB_H
#define JOB_H

#include <time.h>
#include "protocol.h"

typedef enum {
    QUEUED,
    RUNNING,
    DONE,
    KILLED,
    CANCELLED
} JobState;

typedef struct {
    int id;
    int timeout;
    int priority;

    char command[MAX_LINE];

    int active;
    JobState state;
    time_t submitted_at;
    int worker;
    char result[48];
} job_t;

#endif