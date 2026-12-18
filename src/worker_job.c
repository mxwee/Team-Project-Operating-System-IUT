#define _GNU_SOURCE
#include "worker_job.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double seconds_since(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start->tv_sec) +
           (double)(now.tv_nsec - start->tv_nsec) / 1000000000.0;
}

int worker_run_job(const char *command, unsigned timeout_seconds,
                   const atomic_int *stop, struct job_result *result)
{
    char path[] = "/tmp/soc-worker-XXXXXX";
    struct timespec started, pause_time = {0, 10000000};
    int fd, status, saved_errno;
    pid_t pid, waited;
    int reason = STOP_NONE;

    if (!command || !stop || !result || timeout_seconds == 0) {
        errno = EINVAL;
        return -1;
    }
    memset(result, 0, sizeof *result);
    fd = mkostemp(path, O_CLOEXEC);
    if (fd < 0)
        return -1;

    pid = fork();
    if (pid == -1) {
        saved_errno = errno;
        close(fd);
        unlink(path);
        errno = saved_errno;
        return -1;
    }
    if (pid == 0) {
        // A group lets a single signal stop both sh and children it starts.
        if (setpgid(0, 0) == -1 || dup2(fd, STDOUT_FILENO) == -1 ||
            dup2(fd, STDERR_FILENO) == -1)
            _exit(127);
        close(fd);
        signal(SIGPIPE, SIG_DFL);
        execl("/bin/sh", "sh", "-c", command, (char *)NULL);
        _exit(127);
    }
    close(fd);
    result->pid = pid;
    (void)setpgid(pid, pid); // May race with the child's exec; child sets it too. 
    clock_gettime(CLOCK_MONOTONIC, &started);

    for (;;) {
        waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid)
            break;
        if (waited == -1) {
            if (errno == EINTR)
                continue;
            saved_errno = errno;
            kill(-pid, SIGKILL);
            while (waitpid(pid, &status, 0) == -1 && errno == EINTR) {}
            unlink(path);
            errno = saved_errno;
            return -1;
        }
        if (atomic_load(stop) == STOP_CANCEL)
            reason = STOP_CANCEL;
        else if (atomic_load(stop) == STOP_SHUTDOWN)
            reason = STOP_SHUTDOWN;
        else if (seconds_since(&started) >= timeout_seconds)
            reason = 3; /* timeout is a local reason, not a stop request */
        if (reason != STOP_NONE) {
            kill(-pid, SIGKILL);
            do {
                waited = waitpid(pid, &status, 0);
            } while (waited == -1 && errno == EINTR);
            if (waited == -1) {
                saved_errno = errno;
                unlink(path);
                errno = saved_errno;
                return -1;
            }
            break;
        }
        nanosleep(&pause_time, NULL);
    }

    if (reason == STOP_CANCEL) {
        result->kind = JOB_CANCELLED;
    } else if (reason == STOP_SHUTDOWN) {
        result->kind = JOB_SIGNAL;
        result->number = SIGKILL;
    } else if (reason != STOP_NONE) {
        result->kind = JOB_TIMEOUT;
    } else if (WIFEXITED(status)) {
        result->kind = JOB_DONE;
        result->number = WEXITSTATUS(status);
    } else {
        result->kind = JOB_SIGNAL;
        result->number = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    }
    snprintf(result->output_path, sizeof result->output_path, "%s", path);
    return 0;
}
