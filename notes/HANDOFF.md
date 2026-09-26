# Handoff log

Keep this file current. Update it at the end of every work session, before closing a chat.
A new chat should be able to continue from this file, notes/CONTRACT.md and the repo alone.

Last updated: 25 Sep 2026

## Project in one paragraph

COL724 Assignment 2. Part A: multithreaded TCP file server in C++17 with an explicit request
queue and four scheduling policies (fcfs, sjf, rr, drr), a client (put, get, load), per-request
metrics CSV, and six measured runs. Part B: a load balancer in front of four copies of the
Part A server, with health checks, two selection algorithms and a kill -9 test.
Full text: docs/assignment2.pdf. Part A due 30 Sep 2026, Part B due 15 Oct 2026.

## Environment

Windows laptop, WSL2 Ubuntu 26.04, g++ 15.2, GNU make 4.4, git 2.53, python3 3.14 with
matplotlib and numpy, OpenBSD netcat. Project lives at ~/col724-assignment2 inside WSL.
GitHub repo (private): Suraj-Raj-7/col724-assignment2, SSH login working for Suraj.
Siddhesh still has to add his own SSH key and accept the collaborator invite.

## Status

Done:
- [x] Environment checked, repo created and linked
- [x] Folder skeleton, Makefile, .gitignore, default config.json
- [x] Config parser (src/config.cpp), tested on 16 good and bad files in both modes
- [x] Placeholder server.cpp and client.cpp so that make works
- [x] notes/CONTRACT.md, notes/HANDOFF.md, notes/STUDY_NOTES.md

Server (Suraj):
- [x] S1 flag parsing and validation (A1), file directory check
- [x] S2 listener, parser stage with receive timeout, HEALTH, ERR replies (A5, A24, A25)
- [x] S3 request queue, fcfs and sjf, GET and PUT transfer (A10, A11)
- [x] S4 rr with whole-line rounds, forfeiture, A14 (A12 to A14)
- [x] S5 drr with deficit (A15, A16)
- [x] S6 metrics, CSV, summary with a14_fired, graceful shutdown (A18 to A23, A26)
- [x] S7 --p batching (A8)

All seven tested by hand (see notes/STUDY_NOTES.md section 5 for the traces): GET, PUT,
HEALTH and all four ERR cases over the real wire protocol; fcfs and sjf ordering (sjf
verified via server-side start_ns timestamps, not client-side timing which is too noisy);
rr against a file with known line lengths, hand-predicted 4 rounds / 40 forfeited bytes / 1
A14 firing, server produced exactly that; the same file under drr, same 4 rounds but 0
forfeited bytes as expected; PUT under rr with a 130-byte body and Q=50, exactly 3 rounds
(50, 50, 30), 0 forfeiture, byte-exact storage; graceful shutdown via SIGINT produces the
summary line and a correct CSV every time.

Not yet done on the server side: nothing blocking Part A's core requirements. Still open:
a closer pass on the README wording for our stated design choices, and running the actual
six experiments once the client's load mode exists.

Client (built by Suraj/Claude since Siddhesh had not started yet; Siddhesh should read
through and take ownership from here for load mode tuning and anything he wants to change):
- [x] C1 put and get, flag parsing
- [x] C2 load mode: seeding, closed loop, shared counter, client_threads threads (A4)

Tested with a real client against a real server (not the earlier Python stand-in): put/get
round trip, missing-file error with correct exit code, load with 3 files and 60 requests
producing exactly the right CSV row count and an even GET/PUT split, and a 6-way concurrent
same-filename PUT stress test.

Bug found and fixed during that stress test: PUT temp files were named only after the
target filename, so two concurrent PUTs of the same name could truncate each other mid
transfer. Fixed by including the request id in the temp file name (see
notes/STUDY_NOTES.md section 6 for the full story). This touched src/request.h (added
final_path) and src/server.cpp (handle_put, serve_put_round).

Scripts (built by Suraj/Claude for now, Siddhesh should take over W2 and W3):
- [x] W1 workload generator (see CONTRACT section 7). Checked against the real server: the
      long-line files show far more forfeited bytes than same-size plain files, and A14
      fires hundreds of times over a 200-request sanity run, confirming the file layout
      actually exercises what A29 wants discussed.
- [ ] W2 experiment runner for the six runs
- [ ] W3 analysis script and plots (A21, A22, A28, A29)

Then: README, report (6 pages max), packaging script, zip.

Scripts (built by Suraj/Claude for now, Siddhesh should take over the analysis piece, W3):
- [x] W1 workload generator (see CONTRACT section 7)
- [x] W2 experiment runner (scripts/run_experiments.py). Ran all six full-size (1000
      request) runs end to end in sandbox as a pipeline check (not the real submission
      numbers, A28 requires one machine, one sitting, on Suraj's or Siddhesh's own laptop).
      Every run produced exactly 1005 CSV rows, and a quick p50/p99/throughput check on the
      real numbers matched scheduling theory: sjf lowest p50 but highest p99 of any t4 run
      (starvation, A11), rr/drr far lower p50 and p99 than fcfs/sjf, rr keeping its fairness
      advantage even with one worker thread (rr_t1 vs fcfs_t1). Full story in
      notes/STUDY_NOTES.md section 8.
- [ ] W3 analysis script and plots (A21, A22, A29): still needed, turns the six CSVs into
      the actual report tables and figures. Next thing to build.

Config: config_t1.json added (server_threads=1 variant of config.json, used by the fcfs_t1
and rr_t1 runs per A28).

## Design decisions already made

These are the places where the assignment leaves the choice to us. State them in the README.

- Q is 4096 bytes in all rr and drr runs.
- Header read timeout is 2 seconds (SO_RCVTIMEO on the accepted socket).
- For PUT the server sends the first `OK 0` right after the header is parsed and admitted,
  and the final `OK 0` after the body is on disk.
- Requests that end in ERR are not written to the CSV.
- A14 is applied only when the oversized line is the first line of a round. If the oversized
  line comes up in the middle of a round, that round ends normally (and forfeits what is left),
  and the line is sent in full at the start of the next round, which counts as one A14 firing.
- PUT bodies are written to a temporary file named after the request id and renamed over the
  target when finished. GET keeps its file open across rounds, so a PUT that replaces the file
  in the middle of a GET does not change what that GET sends.
- send() and recv() are always looped for short counts. MSG_NOSIGNAL on send, so a closed
  client does not kill the server with SIGPIPE.
- Queue: one mutex and one condition variable. A deque for fcfs, rr, drr. A priority queue keyed
  on (declared bytes, admission sequence) for sjf.

## Build and test

    make            builds ./server and ./client
    make clean
    ./server --config config.json     (placeholder for now, only checks the config)

Manual protocol checks are done with nc, for example: printf 'HEALTH\n' | nc 127.0.0.1 9000

## Known issues

None yet.

## Do not submit

notes/, docs/, .git, build/, binaries, store/, scratch files. Package by whitelist (CONTRACT section 9).

## Starting a new chat

Give the new chat: the assignment PDF, notes/CONTRACT.md, this file, and a zip of the repo
(without .git and build/). Say which milestone it owns. Only one chat edits a given file.
The style rules in CONTRACT section 8 apply to every chat.
