# SOC 3010 Operating Systems — Term Project
## Distributed Job Runner System

Team number: 09

**Team leader: FILL IN THE CONFIRMED NAME/ID BEFORE SUBMISSION.**

| Component | Owner |
| --- | --- |
| Protocol and Client | U2410253 |
| Scheduler and Policy | U2410246 |
| Worker and Limits | U2410255 |
| Durability and Recovery | U2410189 |
| Operations and Report | U2410285 |
| Testing and Load | U2410037 |

The assignment PDFs and original journal header are in `Resources/`. The actual journal header used by the server is `src/journal.h`, identical to the supplied header.

## Build

On Ubuntu 22.04 or 24.04:

```sh
sudo apt install build-essential netcat-openbsd
make
```

The executables are `server`, `worker`, and `client` in the repository root. No Python or external libraries are required to build them.

## Run on one machine (development)

Use three terminals, all inside the repository. Terminal 1:

```sh
./server 5000
```

Terminal 2:

```sh
./worker 127.0.0.1 5000 1
```

Terminal 3:

```sh
./client 127.0.0.1 5000 submit 'echo hello' 10
./client 127.0.0.1 5000 status T09-1
./client 127.0.0.1 5000 fetch T09-1
```

Replace `T09-1` with the actual returned ID, which can be different after a restart. `K` is the maximum number of jobs the worker runs at once (default 1).

## Protocol

See `include/protocol.h`. Control messages end in a newline. REPORT and OUTPUT carry a byte count followed by exactly that many bytes, so output is not required to end in a newline.

The server uses `poll()` to read many connections without a silent client blocking another. All journal and job table updates happen in the same event loop. Each worker supervises jobs in threads, creates child process groups, captures output to temporary files, and reaps the child. The server stores finished output in `out/` and appends state changes to `jobs.log` before replying. On restart, RUNNING jobs return to QUEUED.

## Scheduling

Higher effective priority is dispatched first; every five seconds of waiting adds one point (capped at 9). Equal effective priorities are ordered by increasing job ID. The age counter starts again after server recovery. The FIFO function is also available for the scheduler unit tests. A real run with a busy K=1 worker and queued priority 1, 9, 9 jobs produced:

```text
job T09-1 sent (priority=0)
job T09-3 sent (priority=9)
job T09-4 sent (priority=9)
job T09-2 sent (priority=1)
```

## Verify

Stop any manual server and worker first. Run the suite in a fresh/disposable clone: it **deletes jobs.log and out/** in the current repository for its recovery tests.

```sh
make clean
make
make check
```

`make check` runs scheduler unit tests and all 13 end-to-end checks. Use `env PORT=5001 KEEP_LOGS=1 make check` for a different port and retained logs. The silent-client test uses `nc` if installed, otherwise Python 3. Individual scripts are listed in `tests/README.md`.

## Fair: two machines

Build the same reviewed commit on both machines. On the server machine run `ip a` and `./server 5000`. On the worker machine run `ip a`, then `./worker SERVER_IP 5000 1` using the actual server address. Submit, check status and fetch using `./client SERVER_IP 5000 ...` on either machine. Kill only your test server with `kill -9 PID`, restart it in the same directory, and restart the worker to demonstrate recovery. Use either two laptops or two separate Ubuntu VMs, share both screens and show the uploaded commit via `git log -1`.

Before final submission, confirm the team leader above, add the actual `report.pdf` (four pages, six required headings), verify all tests on fresh Ubuntu and run across two machines. Do not commit binaries, `build/`, `jobs.log`, or `out/`. The current integration candidate was tested on Linux locally; remote-machine verification is still a team task.
