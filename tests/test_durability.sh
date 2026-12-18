#!/usr/bin/env bash
# Part 2 durability & crash recovery check (Details 2 S4 Row 13).

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/lib.sh
source "$SCRIPT_DIR/lib.sh"

check_row13_durability() {
    # Ensure a clean slate for Row 13
    if [ -n "$WORKER_PID" ]; then
        stop_pid "$WORKER_PID" 2000
        WORKER_PID=""
    fi
    if [ -n "$SERVER_PID" ]; then
        stop_pid "$SERVER_PID" 2000
        SERVER_PID=""
    fi
    clean_state_files

    if ! start_server "$PORT"; then
        fail_check "Row 13: durability across kill -9" "failed to start initial server (log: $(tr '\n' ' ' <"$SERVER_LOG" 2>/dev/null))"
        return 1
    fi
    if ! start_worker "$HOST" "$PORT" "$WORKER_K"; then
        fail_check "Row 13: durability across kill -9" "failed to start initial worker (log: $(tr '\n' ' ' <"$WORKER_LOG" 2>/dev/null))"
        return 1
    fi

    local id_a id_b id_c id_d
    if ! submit_job "echo a" 10; then
        fail_check "Row 13: durability across kill -9" "submit A failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    id_a="$LAST_JOB_ID"

    sleep 2

    if ! submit_job "sleep 4" 20; then
        fail_check "Row 13: durability across kill -9" "submit B failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    id_b="$LAST_JOB_ID"

    if ! submit_job "echo c" 10; then
        fail_check "Row 13: durability across kill -9" "submit C failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    id_c="$LAST_JOB_ID"

    sleep 1

    # Kill server with SIGKILL (-9) and worker with SIGTERM
    kill -9 "$SERVER_PID" 2>/dev/null || true
    kill -TERM "$WORKER_PID" 2>/dev/null || true

    if ! wait_pid_exit_ms "$SERVER_PID" 4000 >/dev/null; then
        fail_check "Row 13: durability across kill -9" "server did not exit after kill -9"
        return 1
    fi
    if ! wait_pid_exit_ms "$WORKER_PID" 4000 >/dev/null; then
        fail_check "Row 13: durability across kill -9" "worker did not exit within 4s after kill -TERM"
        return 1
    fi
    SERVER_PID=""
    WORKER_PID=""

    # Restart server and worker on the same port
    if ! start_server "$PORT" "$WORK_DIR/server_restart.log"; then
        fail_check "Row 13: durability across kill -9" "restarted server failed (log: $(tr '\n' ' ' <"$WORK_DIR/server_restart.log" 2>/dev/null))"
        return 1
    fi
    if ! start_worker "$HOST" "$PORT" "$WORKER_K" "$WORK_DIR/worker_restart.log"; then
        fail_check "Row 13: durability across kill -9" "restarted worker failed (log: $(tr '\n' ' ' <"$WORK_DIR/worker_restart.log" 2>/dev/null))"
        return 1
    fi

    sleep 12

    status_job "$id_a" || true
    if [ "$CLIENT_RC" -ne 0 ] || [ "$LAST_STATUS" != "$id_a DONE 0" ]; then
        fail_check "Row 13: durability across kill -9" "job A ($id_a) expected '$id_a DONE 0', got '$LAST_STATUS' (rc=$CLIENT_RC)"
        return 1
    fi

    status_job "$id_b" || true
    if [ "$CLIENT_RC" -ne 0 ] || [ "$LAST_STATUS" != "$id_b DONE 0" ]; then
        fail_check "Row 13: durability across kill -9" "job B ($id_b) expected '$id_b DONE 0', got '$LAST_STATUS' (rc=$CLIENT_RC)"
        return 1
    fi

    status_job "$id_c" || true
    if [ "$CLIENT_RC" -ne 0 ] || [ "$LAST_STATUS" != "$id_c DONE 0" ]; then
        fail_check "Row 13: durability across kill -9" "job C ($id_c) expected '$id_c DONE 0', got '$LAST_STATUS' (rc=$CLIENT_RC)"
        return 1
    fi

    fetch_job "$id_a" || true
    local out_a
    out_a="$(first_line "$LAST_FETCH")"
    if [ "$CLIENT_RC" -ne 0 ] || [ "$out_a" != "a" ]; then
        fail_check "Row 13: durability across kill -9" "fetch A ($id_a) expected 'a', got '$out_a' (rc=$CLIENT_RC)"
        return 1
    fi

    fetch_job "$id_c" || true
    local out_c
    out_c="$(first_line "$LAST_FETCH")"
    if [ "$CLIENT_RC" -ne 0 ] || [ "$out_c" != "c" ]; then
        fail_check "Row 13: durability across kill -9" "fetch C ($id_c) expected 'c', got '$out_c' (rc=$CLIENT_RC)"
        return 1
    fi

    if ! submit_job "echo d" 10; then
        fail_check "Row 13: durability across kill -9" "submit D after restart failed (rc=$CLIENT_RC, out='$CLIENT_FIRST')"
        return 1
    fi
    id_d="$LAST_JOB_ID"

    if [ "$id_d" = "$id_a" ] || [ "$id_d" = "$id_b" ] || [ "$id_d" = "$id_c" ]; then
        fail_check "Row 13: durability across kill -9" "new job id D ($id_d) collided with A=$id_a, B=$id_b, or C=$id_c"
        return 1
    fi

    pass_check "Row 13: durability across kill -9" "A=$id_a, B=$id_b, C=$id_c recovered, D=$id_d unique"
    return 0
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    install_cleanup_trap
    if [ "${SKIP_BUILD:-0}" != "1" ]; then
        if ! (cd "$ROOT_DIR" && make); then
            fail_check "Setup: build" "make failed"
            print_summary
            exit 1
        fi
    fi
    check_row13_durability || true
    print_summary
fi
