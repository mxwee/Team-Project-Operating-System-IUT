#!/usr/bin/env bash
# Concurrent client & non-blocking server checks (Details 1 S5.4 Rows 7 & 8).

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/lib.sh
source "$SCRIPT_DIR/lib.sh"

check_row7_eight_clients() {
    local count=8
    local pids=()
    local ids=()
    local i t0 t1 elapsed

    t0="$(now_ms)"
    for i in $(seq 1 "$count"); do
        (
            "$CLIENT_BIN" "$HOST" "$PORT" submit "sleep 2" 10 \
                >"$WORK_DIR/c8_${i}.out" 2>"$WORK_DIR/c8_${i}.err"
        ) &
        pids+=("$!")
    done

    local rc_fail=0
    for i in $(seq 1 "$count"); do
        local idx=$((i - 1))
        if ! wait "${pids[$idx]}"; then
            rc_fail=1
        fi
    done
    t1="$(now_ms)"
    elapsed=$((t1 - t0))

    if [ "$rc_fail" -ne 0 ]; then
        fail_check "Row 7: 8 concurrent clients" "at least one client returned non-zero exit code"
        return 1
    fi

    if [ "$elapsed" -gt 4000 ]; then
        fail_check "Row 7: 8 concurrent clients" "8 submits took ${elapsed}ms (>4000ms limit)"
        return 1
    fi

    for i in $(seq 1 "$count"); do
        local line
        line="$(head -n 1 "$WORK_DIR/c8_${i}.out" | tr -d '\r')"
        if [[ ! "$line" =~ $JOB_ID_REGEX ]]; then
            fail_check "Row 7: 8 concurrent clients" "client $i returned invalid id '$line'"
            return 1
        fi
        ids+=("$line")
    done

    local unique_count
    unique_count="$(printf '%s\n' "${ids[@]}" | sort -u | wc -l | tr -d ' ')"
    if [ "$unique_count" -ne "$count" ]; then
        fail_check "Row 7: 8 concurrent clients" "expected $count distinct ids, got $unique_count (${ids[*]})"
        return 1
    fi

    local wait_start wait_elapsed id
    wait_start="$(now_ms)"
    for id in "${ids[@]}"; do
        wait_elapsed=$(( $(now_ms) - wait_start ))
        local rem=$((25000 - wait_elapsed))
        if [ "$rem" -le 0 ] || ! wait_job_terminal "$id" "$rem"; then
            fail_check "Row 7: 8 concurrent clients" "job $id did not finish within 25s (last: '$LAST_STATUS')"
            return 1
        fi
        if [ "$LAST_STATUS" != "$id DONE 0" ]; then
            fail_check "Row 7: 8 concurrent clients" "job $id expected '$id DONE 0', got '$LAST_STATUS'"
            return 1
        fi
    done

    local total_ms=$(( $(now_ms) - t0 ))
    pass_check "Row 7: 8 concurrent clients" "8 distinct ids in ${elapsed}ms, all DONE 0 in ${total_ms}ms"
    return 0
}

check_row8_silent_client() {
    local nc_pid sleeper_pid="" fifo="$WORK_DIR/nc_silent.fifo"
    if command -v nc >/dev/null 2>&1; then
        rm -f "$fifo"
        mkfifo "$fifo"
        nc "$HOST" "$PORT" <"$fifo" >/dev/null 2>&1 &
        nc_pid=$!
        sleep 10 >"$fifo" &
        sleeper_pid=$!
        EXTRA_PIDS+=("$nc_pid" "$sleeper_pid")
    elif command -v python3 >/dev/null 2>&1; then
        python3 -c 'import socket, sys, time; s=socket.create_connection((sys.argv[1], int(sys.argv[2]))); time.sleep(10); s.close()' "$HOST" "$PORT" &
        nc_pid=$!
        EXTRA_PIDS+=("$nc_pid")
        log_info "netcat unavailable; using a silent Python TCP connection"
    else
        fail_check "Row 8: silent client" "nc or python3 required"
        return 1
    fi

    sleep 0.2

    local ok=1
    if ! submit_job "echo x" 10; then
        fail_check "Row 8: silent nc client does not block submit" "submit failed (rc=$CLIENT_RC, out='$CLIENT_FIRST', err='$CLIENT_ERR')"
        ok=0
    elif [ "$CLIENT_MS" -gt 4000 ]; then
        fail_check "Row 8: silent nc client does not block submit" "submit blocked ${CLIENT_MS}ms (>4000ms)"
        ok=0
    fi

    if [ -n "$sleeper_pid" ]; then kill -KILL "$sleeper_pid" 2>/dev/null || true; wait "$sleeper_pid" 2>/dev/null || true; fi
    kill -KILL "$nc_pid" 2>/dev/null || true
    wait "$nc_pid" 2>/dev/null || true
    rm -f "$fifo"

    if [ "$ok" -eq 0 ]; then
        return 1
    fi

    local job_id="$LAST_JOB_ID"
    if ! wait_job_terminal "$job_id" 6000 || [ "$LAST_STATUS" != "$job_id DONE 0" ]; then
        fail_check "Row 8: silent nc client does not block submit" "job $job_id status '$LAST_STATUS'"
        return 1
    fi

    pass_check "Row 8: silent nc client does not block submit" "id=$job_id in ${CLIENT_MS}ms"
    return 0
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    install_cleanup_trap
    if ! ensure_built_and_started; then
        fail_check "Setup: build and start server/worker" "failed to start test cluster"
        print_summary
        exit 1
    fi
    check_row7_eight_clients || true
    check_row8_silent_client || true
    print_summary
fi
