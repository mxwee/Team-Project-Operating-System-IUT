#!/usr/bin/env bash
# Zero leaked file descriptors check (Details 1 S4.4 & S5.4 Row 11).

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/lib.sh
source "$SCRIPT_DIR/lib.sh"

check_row11_fd_leaks() {
    local iterations="${FD_ITERATIONS:-100}"

    if ! is_alive "$SERVER_PID" || ! is_alive "$WORKER_PID"; then
        fail_check "Row 11: zero leaked file descriptors" "server or worker is not running"
        return 1
    fi

    sleep 0.5
    local srv_before wrk_before
    srv_before="$(count_fds "$SERVER_PID")"
    wrk_before="$(count_fds "$WORKER_PID")"

    if [ "$srv_before" -le 0 ] || [ "$wrk_before" -le 0 ]; then
        fail_check "Row 11: zero leaked file descriptors" "unable to read /proc/<pid>/fd (srv=$srv_before, wrk=$wrk_before)"
        return 1
    fi

    local ids=()
    local i
    for i in $(seq 1 "$iterations"); do
        if ! submit_job "echo hi" 10; then
            fail_check "Row 11: zero leaked file descriptors" "submit #$i failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
            return 1
        fi
        ids+=("$LAST_JOB_ID")
    done

    local start elapsed id
    start="$(now_ms)"
    for id in "${ids[@]}"; do
        elapsed=$(( $(now_ms) - start ))
        local rem=$((60000 - elapsed))
        if [ "$rem" -le 0 ] || ! wait_job_terminal "$id" "$rem"; then
            fail_check "Row 11: zero leaked file descriptors" "job $id did not finish within 60s (last='$LAST_STATUS')"
            return 1
        fi
        if [ "$LAST_STATUS" != "$id DONE 0" ]; then
            fail_check "Row 11: zero leaked file descriptors" "job $id expected '$id DONE 0', got '$LAST_STATUS'"
            return 1
        fi
    done

    sleep 0.5
    local srv_after wrk_after
    srv_after="$(count_fds "$SERVER_PID")"
    wrk_after="$(count_fds "$WORKER_PID")"

    if [ "$srv_after" -ne "$srv_before" ] || [ "$wrk_after" -ne "$wrk_before" ]; then
        fail_check "Row 11: zero leaked file descriptors" \
            "FD count changed after $iterations jobs (server: $srv_before -> $srv_after, worker: $wrk_before -> $wrk_after)"
        return 1
    fi

    pass_check "Row 11: zero leaked file descriptors" \
        "$iterations jobs: server fds $srv_before -> $srv_after, worker fds $wrk_before -> $wrk_after"
    return 0
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    install_cleanup_trap
    if ! ensure_built_and_started; then
        fail_check "Setup: build and start server/worker" "failed to start test cluster"
        print_summary
        exit 1
    fi

    # Warm up one job so any one-time initialization (e.g. out/ or lazy buffers) settles
    if submit_job "echo warmup" 10; then
        wait_job_terminal "$LAST_JOB_ID" 4000 || true
    fi

    check_row11_fd_leaks || true
    print_summary
fi
