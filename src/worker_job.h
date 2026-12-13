#ifndef WORKER_JOB_H
#define WORKER_JOB_H

#include <stdatomic.h>
#include <sys/types.h>

/* A controller (the network worker) can set stop to STOP_CANCEL or
 * STOP_SHUTDOWN while worker_run_job is running in its own thread. */
enum stop_reason { STOP_NONE = 0, STOP_CANCEL = 1, STOP_SHUTDOWN = 2 };
enum job_result_kind { JOB_DONE, JOB_TIMEOUT, JOB_CANCELLED, JOB_SIGNAL };

struct job_result {
    enum job_result_kind kind;
    int number;              /* exit code for DONE, signal for SIGNAL */
    char output_path[64];    /* temporary file; caller must unlink after reporting */
    pid_t pid;               /* child PID, for inspection while running */
};

/* Returns 0 with result set, -1 on local failure (errno set).
 * Creates a separate process group and combines stdout and stderr in one file.
 * Caller is responsible for serializing delivery of results to the server. */
int worker_run_job(const char *command, unsigned timeout_seconds,
                   const atomic_int *stop, struct job_result *result);

#endif
