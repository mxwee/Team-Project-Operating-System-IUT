#!/usr/bin/env bash
# Shared helper library for Team 09 Distributed Job Runner test suite.
# Covers contract checks from Term Project Details 1 (S5.2-S5.4) and Details 2 (S4).

if [ "${_JOBRUNNER_LIB_SH_LOADED:-0}" = "1" ]; then
    return 0
fi
_JOBRUNNER_LIB_SH_LOADED=1

export LC_ALL=C

TESTS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$TESTS_DIR/.." && pwd)"

HOST="${HOST:-127.0.0.1}"
PORT="${PORT:-5000}"
WORKER_K="${WORKER_K:-1}"
TEAM_PREFIX="${TEAM_PREFIX:-T09}"
JOB_ID_REGEX="${JOB_ID_REGEX:-^T0?9-[0-9]+$}"

SERVER_BIN="${SERVER_BIN:-$ROOT_DIR/server}"
WORKER_BIN="${WORKER_BIN:-$ROOT_DIR/worker}"
CLIENT_BIN="${CLIENT_BIN:-$ROOT_DIR/client}"

WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/jobrunner-test.XXXXXX")"
SERVER_LOG="$WORK_DIR/server.log"
WORKER_LOG="$WORK_DIR/worker.log"

SERVER_PID=""
WORKER_PID=""
EXTRA_PIDS=()

PASS_COUNT=0
FAIL_COUNT=0
FAILED_NAMES=()

now_ms() {
    if [ -n "${EPOCHREALTIME:-}" ]; then
        local sec frac
        sec="${EPOCHREALTIME%.*}"
        frac="${EPOCHREALTIME#*.}000"
        echo "${sec}${frac:0:3}"
    else
        python3 -c 'import time; print(int(time.time()*1000))'
    fi
}

log_info() {
    printf '[INFO] %s\n' "$*"
}

pass_check() {
    local name="$1"
    local detail="${2:-}"
    PASS_COUNT=$((PASS_COUNT + 1))
    if [ -n "$detail" ]; then
        printf '[PASS] %s -- %s\n' "$name" "$detail"
    else
        printf '[PASS] %s\n' "$name"
    fi
}

fail_check() {
    local name="$1"
    local detail="${2:-}"
    FAIL_COUNT=$((FAIL_COUNT + 1))
    FAILED_NAMES+=("$name")
    if [ -n "$detail" ]; then
        printf '[FAIL] %s -- %s\n' "$name" "$detail" >&2
    else
        printf '[FAIL] %s\n' "$name" >&2
    fi
}

print_summary() {
    local total=$((PASS_COUNT + FAIL_COUNT))
    printf '\n=== Test Summary: %d/%d passed, %d failed ===\n' "$PASS_COUNT" "$total" "$FAIL_COUNT"
    if [ "$FAIL_COUNT" -gt 0 ]; then
        printf 'Failed checks:\n'
        local n
        for n in "${FAILED_NAMES[@]}"; do
            printf '  - %s\n' "$n"
        done
        return 1
    fi
    return 0
}

is_alive() {
    local pid="$1"
    [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null
}

wait_pid_exit_ms() {
    local pid="$1"
    local max_ms="$2"
    local start elapsed
    start="$(now_ms)"
    while is_alive "$pid"; do
        elapsed=$(( $(now_ms) - start ))
        if [ "$elapsed" -ge "$max_ms" ]; then
            return 1
        fi
        sleep 0.05
    done
    wait "$pid" 2>/dev/null || true
    echo $(( $(now_ms) - start ))
    return 0
}

stop_pid() {
    local pid="$1"
    local grace_ms="${2:-2000}"
    if [ -z "$pid" ]; then
        return 0
    fi
    if is_alive "$pid"; then
        kill -TERM "$pid" 2>/dev/null || true
        if ! wait_pid_exit_ms "$pid" "$grace_ms" >/dev/null; then
            kill -KILL "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
        fi
    else
        wait "$pid" 2>/dev/null || true
    fi
}

cleanup_all() {
    local pid
    for pid in "${EXTRA_PIDS[@]:-}"; do
        [ -n "$pid" ] && kill -KILL "$pid" 2>/dev/null || true
        [ -n "$pid" ] && wait "$pid" 2>/dev/null || true
    done
    EXTRA_PIDS=()

    if [ -n "$WORKER_PID" ]; then
        stop_pid "$WORKER_PID" 2000
        WORKER_PID=""
    fi
    if [ -n "$SERVER_PID" ]; then
        stop_pid "$SERVER_PID" 2000
        SERVER_PID=""
    fi

    if [ "${KEEP_LOGS:-0}" != "1" ] && [ -d "$WORK_DIR" ]; then
        rm -rf "$WORK_DIR"
    elif [ -d "$WORK_DIR" ]; then
        log_info "Logs kept at $WORK_DIR"
    fi
}

install_cleanup_trap() {
    trap cleanup_all EXIT INT TERM
}

clean_state_files() {
    rm -rf "$ROOT_DIR/jobs.log" "$ROOT_DIR/out"
}

wait_for_log_pattern() {
    local file="$1"
    local pattern="$2"
    local pid="$3"
    local timeout_ms="${4:-4000}"
    local start elapsed
    start="$(now_ms)"
    while true; do
        if [ -f "$file" ] && grep -Fq "$pattern" "$file"; then
            return 0
        fi
        if ! is_alive "$pid"; then
            return 1
        fi
        elapsed=$(( $(now_ms) - start ))
        if [ "$elapsed" -ge "$timeout_ms" ]; then
            return 1
        fi
        sleep 0.05
    done
}

start_server() {
    local port="${1:-$PORT}"
    local log_file="${2:-$SERVER_LOG}"
    : > "$log_file"
    (
        cd "$ROOT_DIR"
        exec "$SERVER_BIN" "$port"
    ) >"$log_file" 2>&1 &
    SERVER_PID=$!
    wait_for_log_pattern "$log_file" "server: listening on port $port" "$SERVER_PID" 4000
}

start_worker() {
    local host="${1:-$HOST}"
    local port="${2:-$PORT}"
    local k="${3:-$WORKER_K}"
    local log_file="${4:-$WORKER_LOG}"
    : > "$log_file"
    (
        cd "$ROOT_DIR"
        exec "$WORKER_BIN" "$host" "$port" "$k"
    ) >"$log_file" 2>&1 &
    WORKER_PID=$!
    wait_for_log_pattern "$log_file" "worker: connected to $host:$port, K=$k" "$WORKER_PID" 4000
}

first_line() {
    printf '%s' "$1" | head -n 1 | tr -d '\r'
}

# Runs client and sets globals:
#   CLIENT_OUT, CLIENT_FIRST, CLIENT_ERR, CLIENT_RC, CLIENT_MS
run_client() {
    local out_f="$WORK_DIR/client.out.$$"
    local err_f="$WORK_DIR/client.err.$$"
    local t0 t1
    t0="$(now_ms)"
    "$CLIENT_BIN" "$HOST" "$PORT" "$@" >"$out_f" 2>"$err_f"
    CLIENT_RC=$?
    t1="$(now_ms)"
    CLIENT_MS=$((t1 - t0))
    CLIENT_OUT="$(cat "$out_f")"
    CLIENT_ERR="$(cat "$err_f")"
    CLIENT_FIRST="$(head -n 1 "$out_f" | tr -d '\r')"
    rm -f "$out_f" "$err_f"
    return 0
}

submit_job() {
    local cmd="$1"
    local timeout="$2"
    local priority="${3:-}"
    if [ -n "$priority" ]; then
        run_client submit "$cmd" "$timeout" "$priority"
    else
        run_client submit "$cmd" "$timeout"
    fi
    if [ "$CLIENT_RC" -ne 0 ]; then
        return 1
    fi
    if [[ ! "$CLIENT_FIRST" =~ $JOB_ID_REGEX ]]; then
        return 1
    fi
    LAST_JOB_ID="$CLIENT_FIRST"
    return 0
}

status_job() {
    local id="$1"
    run_client status "$id"
    LAST_STATUS="$CLIENT_FIRST"
    return "$CLIENT_RC"
}

cancel_job() {
    local id="$1"
    run_client cancel "$id"
    LAST_CANCEL="$CLIENT_FIRST"
    return "$CLIENT_RC"
}

fetch_job() {
    local id="$1"
    run_client fetch "$id"
    LAST_FETCH="$CLIENT_OUT"
    return "$CLIENT_RC"
}

wait_job_terminal() {
    local id="$1"
    local max_ms="${2:-10000}"
    local start elapsed
    start="$(now_ms)"
    while true; do
        status_job "$id" || true
        case "$LAST_STATUS" in
            "$id DONE "*|"$id KILLED "*|"$id CANCELLED")
                return 0
                ;;
        esac
        elapsed=$(( $(now_ms) - start ))
        if [ "$elapsed" -ge "$max_ms" ]; then
            return 1
        fi
        sleep 0.2
    done
}

wait_job_running() {
    local id="$1"
    local max_ms="${2:-4000}"
    local start elapsed
    start="$(now_ms)"
    while true; do
        status_job "$id" || true
        if [ "$LAST_STATUS" = "$id RUNNING" ]; then
            return 0
        fi
        elapsed=$(( $(now_ms) - start ))
        if [ "$elapsed" -ge "$max_ms" ]; then
            return 1
        fi
        sleep 0.1
    done
}

count_fds() {
    local pid="$1"
    if [ ! -d "/proc/$pid/fd" ]; then
        echo "-1"
        return 1
    fi
    ls -1 "/proc/$pid/fd" 2>/dev/null | wc -l | tr -d ' '
}

check_no_zombies_for_pid() {
    local pid="$1"
    local zlines
    zlines="$(ps -o pid=,ppid=,stat=,comm= --ppid "$pid" 2>/dev/null | awk '$3 ~ /^Z/')"
    if [ -n "$zlines" ]; then
        printf '%s\n' "$zlines"
        return 1
    fi
    return 0
}

ensure_built_and_started() {
    if [ "${SKIP_BUILD:-0}" != "1" ]; then
        if ! (cd "$ROOT_DIR" && make); then
            echo "Build failed" >&2
            return 1
        fi
    fi
    if [ ! -x "$SERVER_BIN" ] || [ ! -x "$WORKER_BIN" ] || [ ! -x "$CLIENT_BIN" ]; then
        echo "Missing server/worker/client binaries" >&2
        return 1
    fi
    clean_state_files
    if ! start_server "$PORT"; then
        echo "Server failed to start (log: $(cat "$SERVER_LOG" 2>/dev/null))" >&2
        return 1
    fi
    if ! start_worker "$HOST" "$PORT" "$WORKER_K"; then
        echo "Worker failed to start (log: $(cat "$WORKER_LOG" 2>/dev/null))" >&2
        return 1
    fi
    return 0
}
