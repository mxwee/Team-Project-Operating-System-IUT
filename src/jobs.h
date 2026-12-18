#ifndef JOBS_H
#define JOBS_H
#include "protocol.h"
#include <stdio.h>

#include "job.h"

job_t *jobs_next(void);
int jobs_open(void);
job_t *jobs_find(const char *id);
job_t *jobs_submit(int timeout, int priority, const char *command);
void jobs_assign(job_t *job, int worker);
void jobs_disconnect(int worker);
int jobs_finish(job_t *job, const char *result, FILE *output);
FILE *jobs_output(const char *id);
#endif
