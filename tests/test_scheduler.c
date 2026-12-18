#include <stdio.h>
#include <assert.h>
#include "../include/scheduler.h"

static void test_fifo(void)
{
    job_t jobs[] = {
        {.id = 3, .priority = 5, .active = 1, .state = QUEUED},
        {.id = 1, .priority = 2, .active = 1, .state = QUEUED},
        {.id = 2, .priority = 8, .active = 1, .state = QUEUED}
    };

    assert(scheduler_select_next(jobs, 3, SCHED_FIFO)
           == &jobs[1]);

    printf("[PASS] FIFO scheduling\n");
}

static void test_priority(void)
{
    job_t jobs[] = {
        {.id = 1, .priority = 2, .active = 1, .state = QUEUED},
        {.id = 2, .priority = 8, .active = 1, .state = QUEUED},
        {.id = 3, .priority = 5, .active = 1, .state = QUEUED}
    };

    assert(scheduler_select_next(jobs, 3, SCHED_PRIORITY)
           == &jobs[1]);

    printf("[PASS] Priority scheduling\n");
}

static void test_equal_priority(void)
{
    job_t jobs[] = {
        {.id = 3, .priority = 5, .active = 1, .state = QUEUED},
        {.id = 1, .priority = 5, .active = 1, .state = QUEUED},
        {.id = 2, .priority = 5, .active = 1, .state = QUEUED}
    };

    assert(scheduler_select_next(jobs, 3, SCHED_PRIORITY)
           == &jobs[1]);

    printf("[PASS] Equal priorities\n");
}

static void test_job_states(void)
{
    job_t jobs[] = {
        {.id = 1, .priority = 10, .active = 1, .state = RUNNING},
        {.id = 2, .priority = 9, .active = 1, .state = DONE},
        {.id = 3, .priority = 8, .active = 1, .state = KILLED},
        {.id = 4, .priority = 7, .active = 1, .state = CANCELLED},
        {.id = 5, .priority = 1, .active = 1, .state = QUEUED}
    };

    assert(scheduler_select_next(jobs, 5, SCHED_PRIORITY)
           == &jobs[4]);

    assert(scheduler_select_next(jobs, 5, SCHED_FIFO)
           == &jobs[4]);

    printf("[PASS] Job state filtering\n");
}

static void test_inactive_jobs(void)
{
    job_t jobs[] = {
        {.id = 1, .priority = 10, .active = 0, .state = QUEUED},
        {.id = 2, .priority = 1, .active = 1, .state = QUEUED}
    };

    assert(scheduler_select_next(jobs, 2, SCHED_PRIORITY)
           == &jobs[1]);

    assert(scheduler_select_next(jobs, 2, SCHED_FIFO)
           == &jobs[1]);

    printf("[PASS] Inactive job filtering\n");
}

static void test_empty_queue(void)
{
    job_t jobs[3] = {0};

    assert(scheduler_select_next(jobs, 3, SCHED_FIFO)
           == NULL);

    assert(scheduler_select_next(jobs, 3, SCHED_PRIORITY)
           == NULL);

    printf("[PASS] Empty queue\n");
}

static void test_invalid_arguments(void)
{
    job_t jobs[1] = {0};

    assert(scheduler_select_next(NULL, 1, SCHED_FIFO)
           == NULL);

    assert(scheduler_select_next(jobs, 0, SCHED_FIFO)
           == NULL);

    assert(scheduler_select_next(jobs, -1, SCHED_FIFO)
           == NULL);

    assert(scheduler_select_next(jobs, 1, (SchedulingPolicy)99)
           == NULL);

    printf("[PASS] Invalid arguments\n");
}

static void test_state_unchanged(void)
{
    job_t jobs[] = {
        {.id = 1, .priority = 5, .active = 1, .state = QUEUED}
    };

    assert(scheduler_select_next(jobs, 1, SCHED_FIFO)
           == &jobs[0]);

    assert(jobs[0].state == QUEUED);
    assert(jobs[0].active == 1);

    printf("[PASS] Job state unchanged\n");
}

static void test_aging(void)
{
    time_t now = time(NULL);
    job_t jobs[] = {
        {.id = 1, .priority = 0, .active = 1, .state = QUEUED, .submitted_at = now - 50},
        {.id = 2, .priority = 9, .active = 1, .state = QUEUED, .submitted_at = now}
    };
    assert(scheduler_select_next(jobs, 2, SCHED_PRIORITY) == &jobs[0]);
    puts("[PASS] Priority aging prevents starvation");
}

int main(void)
{
    printf("Running scheduler tests...\n\n");

    test_fifo();
    test_priority();
    test_equal_priority();
    test_job_states();
    test_inactive_jobs();
    test_empty_queue();
    test_invalid_arguments();
    test_state_unchanged();
    test_aging();

    printf("\nAll scheduler tests passed!\n");

    return 0;
}