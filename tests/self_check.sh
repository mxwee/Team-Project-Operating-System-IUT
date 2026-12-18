#!/usr/bin/env bash
# Unattended self-check script running Rows 1-12 (Details 1 S5.4) and Row 13 (Details 2 S4).

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# shellcheck source=tests/lib.sh
source "$SCRIPT_DIR/lib.sh"
# shellcheck source=tests/test_8_clients.sh
source "$SCRIPT_DIR/test_8_clients.sh"
# shellcheck source=tests/test_zombies.sh
source "$SCRIPT_DIR/test_zombies.sh"
# shellcheck source=tests/test_fd_leaks.sh
source "$SCRIPT_DIR/test_fd_leaks.sh"
# shellcheck source=tests/test_durability.sh
source "$SCRIPT_DIR/test_durability.sh"

install_cleanup_trap

check_row1_build_and_start() {
    if [ "${SKIP_BUILD:-0}" != "1" ]; then
        if ! (cd "$ROOT_DIR" && make >"$WORK_DIR/make.log" 2>&1); then
            fail_check "Row 1: build and start server/worker" "make failed: $(tail -n 20 "$WORK_DIR/make.log" | tr '\n' ' ')"
            return 1
        fi
    fi

    if [ ! -x "$SERVER_BIN" ] || [ ! -x "$WORKER_BIN" ] || [ ! -x "$CLIENT_BIN" ]; then
        fail_check "Row 1: build and start server/worker" "missing executables in $ROOT_DIR (server/worker/client)"
        return 1
    fi

    clean_state_files

    if ! start_server "$PORT"; then
        fail_check "Row 1: build and start server/worker" "server start line not seen (log: $(tr '\n' ' ' <"$SERVER_LOG" 2>/dev/null))"
        return 1
    fi

    if ! start_worker "$HOST" "$PORT" 1; then
        fail_check "Row 1: build and start server/worker" "worker start line not seen (log: $(tr '\n' ' ' <"$WORKER_LOG" 2>/dev/null))"
        return 1
    fi

    pass_check "Row 1: build and start server/worker" "server=$SERVER_PID worker=$WORKER_PID K=1"
    return 0
}

check_row2_echo_hello() {
    if ! submit_job "echo hello" 10; then
        fail_check "Row 2: submit/status/fetch echo hello" "submit failed (rc=$CLIENT_RC, out='$CLIENT_FIRST', err='$CLIENT_ERR')"
        return 1
    fi
    local id="$LAST_JOB_ID"

    sleep 2
    if ! wait_job_terminal "$id" 4000; then
        fail_check "Row 2: submit/status/fetch echo hello" "job $id did not finish (last='$LAST_STATUS')"
        return 1
    fi
    if [ "$LAST_STATUS" != "$id DONE 0" ]; then
        fail_check "Row 2: submit/status/fetch echo hello" "expected '$id DONE 0', got '$LAST_STATUS'"
        return 1
    fi

    fetch_job "$id" || true
    local fetched
    fetched="$(first_line "$LAST_FETCH")"
    if [ "$CLIENT_RC" -ne 0 ] || [ "$fetched" != "hello" ]; then
        fail_check "Row 2: submit/status/fetch echo hello" "fetch expected 'hello', got '$fetched' (rc=$CLIENT_RC)"
        return 1
    fi

    pass_check "Row 2: submit/status/fetch echo hello" "id=$id -> DONE 0, output='hello'"
    return 0
}

check_row3_exit_and_stderr() {
    local id1 id2
    if ! submit_job "exit 3" 10; then
        fail_check "Row 3: exit code and combined stderr" "submit 'exit 3' failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    id1="$LAST_JOB_ID"

    if ! submit_job "ls /nonexistent" 10; then
        fail_check "Row 3: exit code and combined stderr" "submit 'ls /nonexistent' failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    id2="$LAST_JOB_ID"

    if ! wait_job_terminal "$id1" 4000 || [ "$LAST_STATUS" != "$id1 DONE 3" ]; then
        fail_check "Row 3: exit code and combined stderr" "job $id1 expected '$id1 DONE 3', got '$LAST_STATUS'"
        return 1
    fi

    if ! wait_job_terminal "$id2" 4000 || [ "$LAST_STATUS" != "$id2 DONE 2" ]; then
        fail_check "Row 3: exit code and combined stderr" "job $id2 expected '$id2 DONE 2', got '$LAST_STATUS'"
        return 1
    fi

    fetch_job "$id2" || true
    if [ "$CLIENT_RC" -ne 0 ] || [[ "$LAST_FETCH" != *"No such file"* ]]; then
        fail_check "Row 3: exit code and combined stderr" "fetch $id2 missing 'No such file' (rc=$CLIENT_RC, out='$LAST_FETCH')"
        return 1
    fi

    pass_check "Row 3: exit code and combined stderr" "$id1 DONE 3, $id2 DONE 2 with stderr captured"
    return 0
}

check_row4_timeout_kill() {
    if ! submit_job "sleep 100" 2; then
        fail_check "Row 4: timeout kill" "submit failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    local id="$LAST_JOB_ID"

    sleep 4
    status_job "$id" || true
    if [ "$CLIENT_RC" -ne 0 ] || [ "$LAST_STATUS" != "$id KILLED TIMEOUT" ]; then
        fail_check "Row 4: timeout kill" "expected '$id KILLED TIMEOUT', got '$LAST_STATUS' (rc=$CLIENT_RC)"
        return 1
    fi

    if pgrep -xf "sleep 100" >/dev/null 2>&1; then
        fail_check "Row 4: timeout kill" "pgrep -xf 'sleep 100' still found a running process"
        return 1
    fi

    pass_check "Row 4: timeout kill" "$id -> KILLED TIMEOUT, no stray sleep 100"
    return 0
}

check_row5_cancel_running() {
    if ! submit_job "sleep 30" 60; then
        fail_check "Row 5: cancel running job" "submit failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    local id="$LAST_JOB_ID"

    sleep 1
    status_job "$id" || true
    if [ "$CLIENT_RC" -ne 0 ] || [ "$LAST_STATUS" != "$id RUNNING" ]; then
        fail_check "Row 5: cancel running job" "expected '$id RUNNING' after 1s, got '$LAST_STATUS' (rc=$CLIENT_RC)"
        return 1
    fi

    cancel_job "$id" || true
    if [ "$LAST_CANCEL" != "$id CANCELLED" ]; then
        fail_check "Row 5: cancel running job" "cancel expected '$id CANCELLED', got '$LAST_CANCEL' (rc=$CLIENT_RC)"
        return 1
    fi

    status_job "$id" || true
    if [ "$LAST_STATUS" != "$id CANCELLED" ]; then
        fail_check "Row 5: cancel running job" "status after cancel expected '$id CANCELLED', got '$LAST_STATUS'"
        return 1
    fi

    # Allow brief moment for worker signal propagation & reap
    local i
    for i in 1 2 3 4 5; do
        if ! pgrep -xf "sleep 30" >/dev/null 2>&1; then
            pass_check "Row 5: cancel running job" "$id RUNNING -> CANCELLED, no stray sleep 30"
            return 0
        fi
        sleep 0.2
    done

    fail_check "Row 5: cancel running job" "pgrep -xf 'sleep 30' still found running process after cancel"
    return 1
}

check_row6_limit_k1() {
    local ids=()
    local i
    local t0
    t0="$(now_ms)"

    for i in 1 2 3; do
        if ! submit_job "sleep 3" 20; then
            fail_check "Row 6: K=1 concurrency limit" "submit #$i failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
            return 1
        fi
        ids+=("$LAST_JOB_ID")
    done

    local max_seen=0
    local all_done=0
    while true; do
        local cnt
        cnt="$(pgrep -xfc "sleep 3" 2>/dev/null || true)"
        [[ "$cnt" =~ ^[0-9]+$ ]] || cnt=0
        if [ "$cnt" -gt "$max_seen" ]; then
            max_seen="$cnt"
        fi
        if [ "$cnt" -gt 1 ]; then
            fail_check "Row 6: K=1 concurrency limit" "observed $cnt concurrent 'sleep 3' processes with K=1"
            return 1
        fi

        local done_cnt=0
        local id
        for id in "${ids[@]}"; do
            status_job "$id" || true
            if [ "$LAST_STATUS" = "$id DONE 0" ]; then
                done_cnt=$((done_cnt + 1))
            fi
        done

        if [ "$done_cnt" -eq 3 ]; then
            all_done=1
            break
        fi

        local elapsed=$(( $(now_ms) - t0 ))
        if [ "$elapsed" -ge 12000 ]; then
            break
        fi
        sleep 0.5
    done

    local total_ms=$(( $(now_ms) - t0 ))
    if [ "$all_done" -ne 1 ]; then
        fail_check "Row 6: K=1 concurrency limit" "not all 3 jobs reached DONE 0 within 12s (${total_ms}ms)"
        return 1
    fi

    pass_check "Row 6: K=1 concurrency limit" "max concurrent=$max_seen, 3x sleep 3 DONE 0 in ${total_ms}ms"
    return 0
}

check_row9_unknown_id() {
    local fake_id="${TEAM_PREFIX}-99999"
    run_client status "$fake_id"
    if [ "$CLIENT_RC" -ne 2 ] || [ "$CLIENT_FIRST" != "$fake_id UNKNOWN" ]; then
        fail_check "Row 9: unknown job id" "expected '$fake_id UNKNOWN' exit 2, got '$CLIENT_FIRST' exit $CLIENT_RC"
        return 1
    fi
    pass_check "Row 9: unknown job id" "$fake_id -> UNKNOWN (exit 2)"
    return 0
}

check_row12_sigterm_shutdown() {
    if ! submit_job "sleep 30" 60; then
        fail_check "Row 12: SIGTERM clean shutdown" "submit failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    local id="$LAST_JOB_ID"

    sleep 1
    kill -TERM "$WORKER_PID" 2>/dev/null || true

    local w_exit_ms
    if ! w_exit_ms="$(wait_pid_exit_ms "$WORKER_PID" 2000)"; then
        fail_check "Row 12: SIGTERM clean shutdown" "worker did not exit within 2s on SIGTERM"
        return 1
    fi
    WORKER_PID=""

    sleep 2
    status_job "$id" || true
    if [ "$CLIENT_RC" -ne 0 ] || [ "$LAST_STATUS" != "$id KILLED SIGNAL 9" ]; then
        fail_check "Row 12: SIGTERM clean shutdown" "expected '$id KILLED SIGNAL 9', got '$LAST_STATUS' (rc=$CLIENT_RC)"
        return 1
    fi

    if pgrep -xf "sleep 30" >/dev/null 2>&1; then
        fail_check "Row 12: SIGTERM clean shutdown" "pgrep -xf 'sleep 30' still found a running process"
        return 1
    fi

    kill -TERM "$SERVER_PID" 2>/dev/null || true
    local s_exit_ms
    if ! s_exit_ms="$(wait_pid_exit_ms "$SERVER_PID" 2000)"; then
        fail_check "Row 12: SIGTERM clean shutdown" "server did not exit within 2s on SIGTERM"
        return 1
    fi
    SERVER_PID=""

    if ! start_server "$PORT" "$WORK_DIR/server_row12_restart.log"; then
        fail_check "Row 12: SIGTERM clean shutdown" "immediate server restart failed (log: $(tr '\n' ' ' <"$WORK_DIR/server_row12_restart.log" 2>/dev/null))"
        return 1
    fi

    if grep -qi "Address already in use" "$WORK_DIR/server_row12_restart.log"; then
        fail_check "Row 12: SIGTERM clean shutdown" "restarted server reported Address already in use"
        return 1
    fi

    pass_check "Row 12: SIGTERM clean shutdown" \
        "worker exited in ${w_exit_ms}ms ($id KILLED SIGNAL 9), server exited in ${s_exit_ms}ms and restarted cleanly"
    return 0
}

main() {
    log_info "Running Team 09 self-check suite (HOST=$HOST PORT=$PORT TEAM_PREFIX=$TEAM_PREFIX)"

    if ! check_row1_build_and_start; then
        print_summary
        exit 1
    fi

    check_row2_echo_hello || true
    check_row3_exit_and_stderr || true
    check_row4_timeout_kill || true
    check_row5_cancel_running || true
    check_row6_limit_k1 || true
    check_row7_eight_clients || true
    check_row8_silent_client || true
    check_row9_unknown_id || true
    check_row10_no_zombies || true
    check_row11_fd_leaks || true
    check_row12_sigterm_shutdown || true
    check_row13_durability || true

    print_summary
}

main "$@"
