# Shared contract, COL724 Assignment 2

Team: Suraj Raj (2026MCS2801) and Siddhesh Pohare (2026MCS2257).
The assignment PDF (docs/assignment2.pdf) is the final authority. This file only fixes the
things both of us depend on, so we can work at the same time. If something here changes,
edit this file in the same commit.

## 1. Who owns what

| Area | Files | Owner |
|---|---|---|
| Config parsing, Makefile, folder layout | src/config.h, src/config.cpp, Makefile, config.json | Suraj (first commit) |
| Server | src/server.cpp and any src/server_*.cpp / .h | Suraj |
| Client (put, get, load) | src/client.cpp | Siddhesh |
| Workload generator, experiment runner, analysis, plots | scripts/ | Siddhesh |
| README and report | README.md, report/ | drafted in parts, one person does the last pass |
| Load balancer (Part B) | src/lb.cpp | decided after Part A |

One owner per file. If you need a change in someone else's file, tell them what and why.

## 2. Working rules

- git pull before starting and before every push. Small commits, plain messages.
- Work inside WSL in the home directory (not under /mnt/c), so file timings are not distorted.
- Build with make. It must compile cleanly under g++ -std=c++17 -Wall -Wextra -pthread.
- Do not commit binaries, build/, store/ or generated junk (the .gitignore covers most of it).
- The six final CSVs and plots go in results/. Scratch runs stay out of the repo.
- Everything we submit must be something we can explain in a viva. When you add a piece,
  add its entry to notes/STUDY_NOTES.md.

## 3. Wire protocol (short form)

Requests: `GET <name>\n`, `PUT <name> <bytes>\n`, `HEALTH\n`.
Replies: `OK <n>\n` or `ERR <reason>\n`.

- GET: server sends `OK <size>\n` then exactly size bytes.
- PUT: client sends header, server sends `OK 0\n`, client sends exactly <bytes> bytes,
  server sends `OK 0\n`.
- HEALTH: server sends `OK <queue depth>\n`.
- One request per connection. The server closes after the last byte of its reply.
- One recv() may return the header and the first bytes of the body. Keep those bytes.
- Byte counts include the final \n of every line.
- A name may not contain `/` and may not be `.` or `..`. The client sends only the base name.
- The client treats `ERR ...`, a closed connection or a short body as a failed request and
  exits non-zero for put/get.

## 4. Config

Fields are exactly as in the assignment. C++ side, already written in src/config.h:

- `Config load_config_or_exit(path, need_lb)` prints `error: <message>` to stderr and exits
  with status 1 on any problem. Server and client call it with need_lb = false. The load
  balancer will call it with true.
- Messages name the field, for example `error: missing required field 'server.port'` and
  `error: field 'server.port' must be an integer`.
- IPs are IPv4 dotted addresses (checked with inet_pton). Ports 1 to 65535. Thread counts 1 to 1024.

## 5. Command lines

Server:
`./server --sched <fcfs|sjf|rr|drr> [--quantum Q] --file <dir> [--p N] [--config path] [--metrics-out path]`

Client:
`./client put <local-path>`, `./client get <name>`, `./client load <workload-dir> --requests N`,
all with optional `--config path`. `--requests` is required for load and rejected otherwise.

Errors in flags: message on stderr, exit status 1 (same style as the config errors).

## 6. Metrics CSV and server summary

Header, exactly:
`request_id,op,filename,bytes,rounds,forfeited_bytes,arrival_ns,start_ns,finish_ns`

- request_id starts at 1 and follows admission order.
- op is GET or PUT. filename is the base name. bytes is the declared size.
- Times are CLOCK_MONOTONIC nanoseconds.
- Requests answered with ERR and HEALTH probes are not in the CSV.
- The seeding PUTs of `load` are in the CSV. The client must finish all of them before it
  starts the timed part, so the analysis drops the first F rows by request_id, where F is the
  number of files in the workload directory.
- On shutdown the server prints a summary to stdout. It must contain the line
  `a14_fired: <count>` (the CSV has no column for it). The runner saves stdout next to the CSV.

## 7. Workload and experiments

Q = 4096 bytes for rr and drr in all runs.

Workload files, in workload/ (names matter, the analysis groups by them):

| File | Size | Lines |
|---|---|---|
| small_short.txt | about 1 KB | 60 to 80 bytes each |
| medium_short.txt | about 30 KB | 60 to 80 bytes each |
| large_short.txt | about 150 KB | 60 to 80 bytes each |
| medium_long.txt | about 30 KB | mostly short lines, with a 6 to 10 KB line after every 20 to 40 short ones |
| large_long.txt | about 150 KB | same idea |

Why the long lines are mixed in and not the whole file: under rr, a file made only of lines
longer than Q sends one line per round and forfeits nothing. Forfeiture (A29) only shows up
when a long line does not fit in what is left of a round, so short lines have to come before it.

Size classes for the tables: small below 5 KB, medium 5 to 60 KB, large above 60 KB.
Long-line files are the two with `long` in the name.

Six runs, 1000 or more requests each, results in results/:
fcfs_t4, sjf_t4, rr_t4, drr_t4 (4 server threads, 8 client threads) and fcfs_t1, rr_t1
(1 server thread). Each run has `<run>.csv` and `<run>.log` (server stdout).
All six on one machine in one sitting, machine otherwise idle.

Analysis rules are the ones in the assignment: nearest-rank percentiles, throughput over
max(finish) minus min(arrival), slowdown as response divided by bytes.

## 8. Style rules for code and text (every chat and every person)

- Ordinary student style. Plain names (fd, buf, n, req, queue_), short comments only where the
  reason is not obvious. No banner comments, no ASCII art, no emoji.
- No em dash, no en dash, no long dash anywhere: code, comments, README, report. Use commas or
  full stops instead.
- No stock phrases (robust, seamless, leverage, comprehensive, "let's dive in", and similar).
- README and report: direct sentences, first person plural where needed, numbers from our own runs.
- Do not copy text from the assignment PDF into the report or README. Say it in our words.

## 9. Not for submission

notes/, docs/, .git, build/, compiled binaries, store/, scratch CSVs. The zip is built from a
list of what goes in, not by zipping the folder, so none of these can slip through.
Zip name: `2026MCS2801 2026MCS2257 A.zip`.

## 10. Dates

Part A due 30 Sep, Part B due 15 Oct. Our own plan for Part A: server and client working by
25 Sep, experiments 26 and 27 Sep, README and report 28 and 29 Sep, 30 Sep kept as spare.
