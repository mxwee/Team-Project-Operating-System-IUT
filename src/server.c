/* server.c - basic job submission and status server
 *
 * Usage: ./server <port> [fifo/priority]
 */

#define _POSIX_C_SOURCE 200112L // so the code compiles on the lab machines
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netdb.h>
#include <errno.h>
#include <signal.h>

#include "../include/protocol.h"
#include "../include/job.h"
#include "../include/scheduler.h"

#define MAX_JOBS 100

static job_t jobs[MAX_JOBS];
static int next_id = 1;
static SchedulingPolicy scheduling_policy = SCHED_FIFO;

//// read one request from client 
static int read_line(int fd, char *buf, size_t size)
{
    size_t i = 0;
    char c;

    while (i < size - 1) {
        ssize_t n = read(fd, &c, 1);

        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }

        if (n == 0) return -1;
        if (c == '\n') break;

        buf[i++] = c;
    }

    buf[i] = '\0';
    return (int)i;
}

//// send the complete response to the client 
static int write_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);

        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }

        if (n == 0) return -1;

        buf += n;
        len -= (size_t)n;
    }

    return 0;
}

//// find job using its ID 
static job_t *find_job(int id)
{
    for (int i = 0; i < MAX_JOBS; i++) {
        if (jobs[i].active && jobs[i].id == id)
            return &jobs[i];
    }

    return NULL;
}

static const char *job_state_to_string(JobState state)
{
    switch (state) {
        case QUEUED:    return "QUEUED";
        case RUNNING:   return "RUNNING";
        case DONE:      return "DONE";
        case KILLED:    return "KILLED";
        case CANCELLED: return "CANCELLED";
        default:        return "UNKNOWN";
    }
}

static void dispatch_next_job(void)
{
    job_t *job = scheduler_select_next(
        jobs,
        MAX_JOBS,
        scheduling_policy
    );

    if (job == NULL)
        return;

    printf(
        "[Scheduler] Selected job: %d, priority: %d\n",
        job->id,
        job->priority
    );

    fflush(stdout);
}

//// handle one client request
static void handle_client(int fd)
{
    char buf[MAX_LINE];
    char reply[MAX_LINE];

    if (read_line(fd, buf, sizeof buf) < 0) {
        close(fd);
        return;
    }

    // handle SUBMIT request
    if (strncmp(buf, "SUBMIT ", 7) == 0) {
        int timeout, priority, offset = 0;

        if (sscanf(buf, "SUBMIT %d %d %n",
                   &timeout, &priority, &offset) != 2 ||
            offset <= 0 || timeout < 1 || buf[offset] == '\0') {

            snprintf(reply, sizeof reply,
                     "%s Invalid SUBMIT request\n", REPLY_ERR);
            write_all(fd, reply, strlen(reply));
            close(fd);
            return;
        }

        // find an empty slot in the job table
        int slot = -1;

        for (int i = 0; i < MAX_JOBS; i++) {
            if (!jobs[i].active) {
                slot = i;
                break;
            }
        }

        if (slot == -1) {
            snprintf(reply, sizeof reply,
                     "%s Job table is full\n", REPLY_ERR);
        } else {
            job_t *job = &jobs[slot];

            job->id = next_id++;
            job->timeout = timeout;
            job->priority = priority;

            snprintf(job->command, sizeof job->command,
                     "%s", buf + offset);

            job->active = 1;
            job->state = QUEUED;
            job->submitted_at = time(NULL);

            dispatch_next_job();

            snprintf(reply, sizeof reply,
                     "%s %d\n", REPLY_OK, job->id);
        }

        write_all(fd, reply, strlen(reply));

    // handle STATUS request
    } else if (strncmp(buf, "STATUS ", 7) == 0) {
        int id;
        char extra;

        if (sscanf(buf, "STATUS %d %c", &id, &extra) != 1 || id < 1) {
            snprintf(reply, sizeof reply,
                     "%s Invalid STATUS request\n", REPLY_ERR);
        } else {
            job_t *job = find_job(id);

            if (job == NULL) {
                snprintf(reply, sizeof reply,
                         "%s %d\n", REPLY_UNKNOWN, id);
            } else {
                // jobs are only stored at this stage
                snprintf(reply, sizeof reply,
                        "%s %d %s\n",
                        REPLY_OK,
                        job->id,
                        job_state_to_string(job->state));
            }
        }

        write_all(fd, reply, strlen(reply));

    } else {
        snprintf(reply, sizeof reply,
                 "%s Unknown request\n", REPLY_ERR);
        write_all(fd, reply, strlen(reply));
    }

    close(fd);
}

//// create and prepare the listening socket
static int create_server(const char *port)
{
    struct addrinfo hints, *res, *p;
    int server_fd = -1;

    memset(&hints, 0, sizeof hints);

    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    if (getaddrinfo(NULL, port, &hints, &res) != 0)
        return -1;

    for (p = res; p != NULL; p = p->ai_next) {
        server_fd = socket(p->ai_family,
                           p->ai_socktype,
                           p->ai_protocol);

        if (server_fd < 0) continue;

        int opt = 1;
        setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR,
                   &opt, sizeof opt);

        if (bind(server_fd, p->ai_addr, p->ai_addrlen) == 0 &&
            listen(server_fd, 10) == 0)
            break;

        close(server_fd);
        server_fd = -1;
    }

    freeaddrinfo(res);
    return server_fd;
}

static int parse_scheduling_policy(const char *policy)
{
    if (strcmp(policy, "fifo") == 0) {
        scheduling_policy = SCHED_FIFO;
        return 0;
    }

    if (strcmp(policy, "priority") == 0) {
        scheduling_policy = SCHED_PRIORITY;
        return 0;
    }

    return -1;
}

int main(int argc, char *argv[])
{
    if (argc != 2 && argc != 3) {
        fprintf(stderr, "Usage: %s <port> [fifo|priority]\n",
                argv[0]);
        return EXIT_BAD;
    }

    if (argc == 3) {
        if (parse_scheduling_policy(argv[2]) != 0) {
            fprintf(stderr, "Invalid scheduling policy: %s\n",
                    argv[2]);
            return EXIT_BAD;
        }
    }

    printf("[Scheduler] Policy: %s\n",
        scheduling_policy == SCHED_FIFO ? "FIFO" : "PRIORITY");

    // prevent the server from terminating if a client disconnects
    signal(SIGPIPE, SIG_IGN);

    int server_fd = create_server(argv[1]);

    if (server_fd < 0) {
        fprintf(stderr, "server: failed to create listening socket\n");
        return EXIT_BAD;
    }

    printf("Server listening on port %s...\n", argv[1]);

    while (1) {
        // wait for a client connection
        int client_fd = accept(server_fd, NULL, NULL);

        if (client_fd < 0) {
            if (errno == EINTR) continue;

            perror("accept");
            continue;
        }

        printf("Client connected\n");

        handle_client(client_fd);
    }

    close(server_fd);
    return EXIT_OK;
}