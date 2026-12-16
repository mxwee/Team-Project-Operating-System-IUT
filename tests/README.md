# Testing and Load Suite (`tests/`)

Automated verification scripts for **SOC 3010 Operating Systems — Term Project** (Details 1 §4.4, §5.2–§5.4 and Details 2 §4).

## Scripts

- [`self_check.sh`](self_check.sh): Unattended end-to-end check running all 13 rows (Rows 1–12 of Details 1 §5.4 and Row 13 of Details 2 §4). Also invoked by `make check` via [`here-will-be-some-tests`](here-will-be-some-tests).
- [`test_8_clients.sh`](test_8_clients.sh): Starts 8 clients concurrently in the same second (Row 7) and verifies a silent `nc` connection does not block another client's `submit` (Row 8).
- [`test_zombies.sh`](test_zombies.sh): Exercises normal exit, non-zero exit, timeout kill, and cancel, then checks `ps -o pid,ppid,stat,comm --ppid <pid>` for any `Z`-state child processes (Row 10).
- [`test_fd_leaks.sh`](test_fd_leaks.sh): Counts `/proc/<pid>/fd` for both `server` and `worker` before and after running 100 `echo hi` jobs (Row 11).
- [`test_durability.sh`](test_durability.sh): Verifies Part 2 journal durability across `kill -9 <server>` and `kill -TERM <worker>` (Row 13).
- [`lib.sh`](lib.sh): Shared helpers for process lifecycle, client execution, output/exit-code assertions, FD counting, and zombie checks.

## Usage

Run the full unattended suite from the repository root:

```sh
make check
# or directly:
./tests/self_check.sh
```

Run individual component checks:

```sh
./tests/test_8_clients.sh
./tests/test_zombies.sh
./tests/test_fd_leaks.sh
./tests/test_durability.sh
```

## Environment Overrides

- `HOST` (default `127.0.0.1`)
- `PORT` (default `5000`)
- `WORKER_K` (default `1`)
- `TEAM_PREFIX` (default `T09`)
- `JOB_ID_REGEX` (default `^T0?9-[0-9]+$`)
- `FD_ITERATIONS` (default `100`)
- `SKIP_BUILD=1` (skip running `make` if binaries are already built)
- `KEEP_LOGS=1` (keep temporary `/tmp/jobrunner-test.*` logs after exit)
