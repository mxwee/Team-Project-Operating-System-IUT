#!/usr/bin/env bash
# Zero zombie process check (Details 1 S4.4 & S5.4 Row 10).

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/lib.sh
source "$SCRIPT_DIR/lib.sh"

check_row10_no_zombies() {
    local z_out=""
    local failed=0

    if ! is_alive "$WORKER_PID"; then
        fail_check "Row 10: zero zombies" "worker (pid=$WORKER_PID) is not running"
        return 1
    fi

    if ! z_out="$(check_no_zombies_for_pid "$WORKER_PID")"; then
        fail_check "Row 10: zero zombies" "zombie child under worker pid=$WORKER_PID: $z_out"
        failed=1
    fi

    if is_alive "$SERVER_PID"; then
        if ! z_out="$(check_no_zombies_for_pid "$SERVER_PID")"; then
            fail_check "Row 10: zero zombies" "zombie child under server pid=$SERVER_PID: $z_out"
            failed=1
        fi
    fi

    if [ "$failed" -eq 0 ]; then
        pass_check "Row 10: zero zombies" "no Z-state children under worker ($WORKER_PID) or server ($SERVER_PID)"
        return 0
    fi
    return 1
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    install_cleanup_trap
    if ! ensure_built_and_started; then
        fail_check "Setup: build and start server/worker" "failed to start test cluster"
        print_summary
        exit 1
    fi

    # Exercise normal exit, non-zero exit, timeout kill, and cancel before checking zombies
    if submit_job "echo zcheck" 10; then
        wait_job_terminal "$LAST_JOB_ID" 4000 || true
    fi
    if submit_job "exit 3" 10; then
        wait_job_terminal "$LAST_JOB_ID" 4000 || true
    fi
    if submit_job "sleep 100" 1; then
        wait_job_terminal "$LAST_JOB_ID" 5000 || true
    fi
    if submit_job "sleep 30" 60; then
        wait_job_running "$LAST_JOB_ID" 3000 || true
        cancel_job "$LAST_JOB_ID" || true
        wait_job_terminal "$LAST_JOB_ID" 4000 || true
    fi

    sleep 0.5
    check_row10_no_zombies || true
    print_summary
fi
