# Study notes (private, not for submission)

Purpose: so that either of us can answer "where did this come from and why" in a viva.
Each section says what the piece does, which clause needs it, where the idea comes from,
what else we could have done, and a few questions with short answers.

Source tags used below:

- [SPEC] stated in the assignment
- [MAN] from a man page or official documentation
- [STD] a standard algorithm or well known technique
- [CHOICE] our decision, where the assignment leaves it open
- [CLAUDE] suggested or drafted by Claude, then checked by us
- [LIB] third party code we vendored

Tick "can explain" only when you really can, without opening the code.

## 1. Environment and git setup

| Command | What it does | Source |
|---|---|---|
| `wsl`, `cd ~` | enter Ubuntu, go to the Linux home directory | [CLAUDE] advice: keep the project on the Linux disk, not /mnt/c, because file access through /mnt/c is slower and would disturb timings |
| `lsb_release -a`, `g++ --version`, `make --version`, `python3 --version`, `git --version` | check what is installed | ordinary tool flags [MAN] |
| `mkdir ~/col724-assignment2`, `git init -b main` | project folder and a new repo with branch named main | [MAN] git-init |
| `git config --global user.name / user.email` | identity written into commits | [MAN] git-config |
| `ssh-keygen -t ed25519 -C "email"` | makes a key pair. Private half stays on the laptop, public half goes to GitHub | [MAN] ssh-keygen, GitHub docs on SSH keys |
| `ssh -T git@github.com` | tests the login, GitHub answers and closes | GitHub docs |
| `git remote add origin git@github.com:Suraj-Raj-7/col724-assignment2.git` | tells git where the repo is | [MAN] git-remote |

Why SSH and not a password: GitHub no longer accepts account passwords for git over HTTPS,
and a key means no prompts on every push.

Why WSL and not Windows: the assignment uses POSIX sockets, pthreads, CLOCK_MONOTONIC, nc and
kill -9. The Windows g++ here is MinGW 6.3, which is too old for C++17 anyway.

- [ ] can explain

## 2. Config parsing (src/config.h, src/config.cpp)

What it does: reads config.json, checks every field, and stops with a message that names the field.

Needed by: [SPEC] "Configuration file" section. Errors must name the field and exit non-zero.

Where it comes from:
- Parsing itself: nlohmann/json v3.11.3, one header in third_party/nlohmann/json.hpp. [LIB] The
  assignment allows a vendored single-header JSON parser. Source is
  https://github.com/nlohmann/json, licence MIT (the licence line is at the top of the header).
- The structure (helpers that build the dotted field name like `server.port`, throw a
  ConfigError, and one wrapper that prints and exits) is our design. [CLAUDE] first draft, then
  tested by hand on 16 config files (missing field, wrong type, float and bool ports, port out of
  range, bad IP, malformed JSON, empty file, only 3 backends, and so on).
- inet_pton for the IP check is from the man page. [MAN]
- Ranges (ports 1 to 65535, threads 1 to 1024) are our choice. [CHOICE]
- The load_balancer section is checked only when need_lb is true, because [SPEC] says Part A
  requires only the server section.

Design notes:
- Integers are checked with is_number_integer() first, because get<int>() on a JSON float
  quietly truncates it and 9000.5 would slip through as 9000.
- config.cpp is compiled once into build/config.o, since json.hpp is about 900 KB of headers
  and compiling it in every file would slow every build.
- Helpers return json by value on purpose. Returning a reference made g++ 13 and newer print a
  dangling-reference warning, and the copies are tiny.

Likely viva questions:
- Why did you not just use `j["server"]["port"].get<int>()`? Because a missing key would give a
  raw library exception with no field name, and a wrong type could be converted silently.
- What happens if load_balancer is missing and you run the server? Nothing, the server never asks for it.
- Why exit(1) inside a helper? Every binary needs the same behaviour on a bad config, so it is
  written once.

- [ ] can explain

## 3. Server: flags, parser stage, queue (to be filled while writing)

## 4. Server: fcfs and sjf (to be filled)

## 5. Server: rr, forfeiture and A14 (to be filled)

## 6. Server: drr (to be filled)

## 7. Metrics, CSV, shutdown (to be filled)

## 8. Client and workload (to be filled)

## 9. Analysis script (scripts/analyze.py)

What it does: reads the six CSVs from results/, drops the first 5 rows of each (the seeding
PUTs from load mode, which are not part of the timed experiment), and computes the statistics
the report requires. Specifically: waiting-time p50 and p99 per run (nearest-rank, as A22
specifies), throughput (A20: N over max finish minus min arrival), the normalised slowdown
table broken down by size class (A21, reference-config runs only), and the rr-versus-drr
comparison (A29: forfeited bytes per size class, a14_fired counts from the .log files, and
slowdown of the long-line files under each policy). Plots are saved as PNG to plots/.

Needed by: [SPEC] A20 (throughput), A21 (normalised slowdown), A22 (nearest-rank percentiles),
A29 (rr vs drr comparison).

Where it comes from:
- Nearest-rank percentile formula (ceil(p/100 * N) - 1) is stated verbatim in A22 [SPEC].
  Used everywhere in place of numpy's percentile, which uses a different interpolation by
  default and would produce slightly different results.
- Size class boundaries (small < 5 KB, medium 5 to 60 KB, large above 60 KB) are from
  notes/CONTRACT.md section 7. [CHOICE]
- Slowdown definition (response_ns / bytes) is A21. [SPEC]
- Long-line files identified by name (medium_long.txt and large_long.txt), matching the
  names fixed in CONTRACT.md section 7. [CHOICE]
- Dropping SEED_ROWS=5 rows: CONTRACT.md section 6 says the analysis drops the first F
  rows by request_id, where F is the number of workload files (5). [SPEC]
- Forfeited bytes and a14_fired: forfeited_bytes comes from the CSV column of the same name.
  a14_fired is parsed from the server's .log file (the shutdown summary line). [SPEC]
- Matplotlib for plots, numpy for array layout in the heatmap. [LIB]
- [CLAUDE] first full draft, reviewed by Siddhesh.

How we checked it:
- Ran on the six sandbox CSVs (from STUDY_NOTES section 8). The waiting p50/p99 numbers
  matched the quick manual check done in that section (sjf_t4 lowest p50, highest p99 of any
  t4 run). The rr_t4 a14_fired count (1835) matches the log file. Forfeited bytes for drr
  are 0 in every size class, as expected since drr banks unused allowance. The plots were
  checked by eye against the printed tables to confirm the bar heights match the numbers.

Likely viva questions:
- Why drop the first 5 rows instead of filtering by a seed flag? The CSV has no seed flag;
  the seed PUTs simply have the lowest request_ids, and there are always exactly 5 (one per
  workload file), so dropping by count is safe and simpler.
- Why nearest-rank and not numpy percentile? A22 specifies the exact formula. Using a
  different interpolation would make our reported numbers not reproducible from our own data
  by someone following the assignment's rules.
- What is normalised slowdown measuring? How badly a policy penalises a request relative to
  how much work that request represented. A large file that took 10x longer than a small file
  might still have a lower slowdown if its byte count was 20x larger.

- [ ] can explain

## 10. Experiments and report (to be filled)

## 11. Part B Load Balancer (src/lb.cpp)

What it does: a layer 4 (TCP) load balancer that sits in front of four backend Part A servers, handling client connections and routing them based on `least-conn` or `least-queue` policies. It maintains health checks to ensure traffic isn't routed to dead servers.

Needed by: [SPEC] Part B of the assignment.

Where it comes from:
- `least-conn` uses an atomic integer per backend, tracking in-flight connections. [CHOICE] We increment just before connecting to the backend, and decrement after the response finishes or connection breaks.
- `least-queue` relies on an explicit `HEALTH` command that the Part A server supports. The LB probes every `health_interval_ms` and saves the `queue_depth`. [CHOICE] We made health checks asynchronous (each has its own thread) so they don't block request routing, and don't stall each other. This is a standard design for production LBs like HAProxy or Envoy.
- The forwarding logic (piping bytes back and forth) uses non-blocking/looped `recv` and `send` to stream bodies. A large PUT body isn't buffered entirely in the LB memory. Instead, it reads chunks from the client and immediately writes them to the backend. [STD]
- If a backend goes down mid-request, B6 requires the LB to close the client connection (for GET) or send an `ERR` (if headers haven't been forwarded). We implemented strict return-checking in `pipe_bytes` and `handle_client` to respect this. [SPEC]
- The LB records health probe results to a CSV log. We use `CLOCK_REALTIME` for the timestamp so the CSV contains wall-clock ms since epoch. [CHOICE]

How we checked it:
- Startup: `start_backends.sh` brings up 4 servers, where `backend1` is intentionally crippled (1 thread).
- `least-conn` load test: When running `./client load`, we observed backend1 handled fewer requests than backends 2-4, proving the LB dynamically steers traffic away from backends that get bogged down with in-flight requests.
- Health log: We observed `rtt_ms` and `queue_depth` being updated correctly in `health.log`.
- `^C` test (B5): Sending SIGINT to the LB produces the required per-backend breakdown of total requests forwarded.

Likely viva questions:
- Why doesn't the LB poll `HEALTH` at the start of every single incoming request to get the freshest queue depth? Because that would add at least 1 RTT of latency to every client request. Polling asynchronously is the standard tradeoff.
- What happens if a backend is `kill -9`'d? The health thread's next `connect()` or `recv()` will fail, marking it unhealthy. Any in-flight requests to it will break their `pipe_bytes` loop, and the LB will close those client sockets. New requests won't be sent there until it recovers.
- Does the LB understand the HTTP-like headers? Yes, it has to parse the first line to identify `PUT` so it knows the `body_bytes` it must forward, and to intercept `HEALTH` checks directed at the LB itself.

- [ ] can explain

## Files that must not go into the submission

notes/ (this folder), docs/, .git, build/, compiled binaries (server, client), store/,
scratch CSVs outside results/. The final list is confirmed when the package script is written.

## 3. Request struct and the queue (src/request.h, src/sched_queue.h/.cpp)

What it does: Request holds everything about one admitted request (the socket, the open
file, how many bytes have moved, the drr deficit, and so on). SchedQueue is the shared,
thread-safe queue that A5 requires: every worker thread pops from the same queue, and the
order things come out in is what makes the four policies behave differently.

Needed by: [SPEC] A5 (explicit queue, policy decides drain order), A17 (preemption must not
lose state, which is why Request carries offset, deficit and leftover bytes instead of the
worker keeping them in local variables that would vanish on requeue).

Where it comes from:
- The mutex plus condition variable pattern for a blocking queue is a standard C++
  concurrency technique. [STD] Any C++ concurrency reference (cppreference's
  std::condition_variable page, or a course like a first pthreads/std::thread lab) shows
  this exact shape: lock, wait on a predicate, take the item, unlock.
- Deciding that fcfs, rr and drr can share one plain FIFO deque, because a preempted request
  just goes back to the tail same as a new arrival, was our design choice after re-reading
  A12 and A15 closely. [CHOICE] The alternative (three separate containers) would have been
  more code for no behavioral difference.
- sjf needing a second, sorted container (kept sorted on insert with std::upper_bound rather
  than a heap) was also our choice. [CHOICE] A std::priority_queue would also have worked,
  we picked an ordered deque because sjf never re-inserts mid-transfer (no preemption, A11),
  so paying the sort cost once on arrival is simpler than juggling heap semantics for no
  benefit.
- [CLAUDE] first full draft, reviewed and then tested against the trace in section 5 below.

Likely viva questions:
- Why can rr and drr share the same requeue mechanism as fcfs? Because "queue order" and
  "how long a request runs once popped" are separate concerns; A12/A15 only change the
  second one.
- What breaks sjf if you used the same deque as fcfs? Nothing would sort it, it would behave
  like fcfs.
- Why deficit is stored per Request and not per file name? Because two different clients
  could in principle GET the same file as two separate requests, each with its own deficit.

- [ ] can explain

## 4. Networking helpers (src/net.h/.cpp)

What it does: the raw socket plumbing, one listening socket, looped send/recv so short
writes and short reads never silently drop bytes, a receive-timeout header reader, and the
small OK/ERR reply helpers.

Needed by: [SPEC] the wire protocol section, A5's requirement that a client which "connects
and then sends nothing" cannot pin a thread forever, and A6's note that a blocking send() may
accept fewer bytes than offered.

Where it comes from:
- socket(), bind(), listen(), accept(), send(), recv(), setsockopt() are all POSIX calls.
  [MAN] man 2 socket, man 2 bind, man 2 listen, man 2 accept, man 2 send, man 2 recv, man 7
  socket (for SO_REUSEADDR and SO_RCVTIMEO).
- Looping over recv()/send() for a fixed byte count is the standard fix for TCP being a
  byte stream, not a message protocol, one system call is never guaranteed to move
  everything you asked for. [STD] This shows up in essentially every sockets textbook
  (Beej's Guide to Network Programming has a `sendall` example that does exactly this).
- MSG_NOSIGNAL on send() so writing to a socket the client already closed raises an error we
  can check (send() returning -1) instead of killing the whole process with SIGPIPE. [MAN]
  man 2 send, the MSG_NOSIGNAL flag. We also call signal(SIGPIPE, SIG_IGN) in main() as a
  second layer of the same protection.
- The header timeout using SO_RCVTIMEO, and treating the leftover bytes after the first
  '\n' as the start of the PUT body, are both explicit requirements from A5 and the
  Framing rules section. [SPEC]
- [CHOICE] 2 second header timeout. Stated in notes/HANDOFF.md and will go in the README.
  Long enough that a normal client is never affected, short enough that a stalled connection
  does not tie things up for long.
- [CLAUDE] first draft, then tested by hand (see section 5): malformed requests, a name with
  a slash, a missing file, a non-numeric byte count, all got the right ERR reason.

Likely viva questions:
- Why not just recv() once and assume you got the whole header? Because TCP can split it
  across multiple packets, especially once flags and directory paths make lines longer than
  one MTU.
- What happens if the client sends the header one byte at a time, very slowly? Each recv()
  call has up to 2 seconds to produce more data; if it stalls past that on any single call,
  read_header_line returns false and we close the connection without a reply, since we
  never got a complete, parseable request.

- [ ] can explain

## 5. Server: policies, rounds, and how each one was tested (src/server.cpp)

What it does: this is the actual scheduling logic. flag parsing and validation (A1), the
accept loop and per-connection parsing threads, the worker threads that pop from the queue,
and the two functions that do the real work: serve_get_round and serve_put_round.

Needed by: [SPEC] almost the whole of section A.3 through A.7 of the assignment.

Where each part comes from:
- Flag parsing (--sched, --quantum required only for rr/drr and rejected otherwise, --file
  must exist, and so on) follows A1 exactly, [SPEC], implemented as a small hand-written
  loop over argv. [CHOICE] We did not use getopt() because the flags take long-form names
  only (--sched, not -s) and a plain loop reads more clearly for a handful of flags.
- valid_name() implements A25 literally: reject empty, ".", "..", or anything containing
  "/". [SPEC]
- serve_get_round() is where A6, A7, A8, A12, A13, A14, A15, A16 all actually live. The
  central idea, read one line, ask "does it fit in what's left of this round", and only
  three things can happen (it fits and we keep going, it's the first line of the round and
  is bigger than a fresh quantum so rr force-sends it and counts an A14, or it doesn't fit
  and the round ends normally with the leftover banked as deficit or forfeited), is a direct
  translation of A12 to A16 into code. [SPEC] for the rules, [CLAUDE] for turning that
  paragraph of English into the actual branching logic, which we then hand-traced against a
  constructed file to check it (below).
- serve_put_round() implements A9 (opaque bytes, no line scanning) and A13's separate PUT
  rule (exact Q bytes per round, no forfeiture). [SPEC]
- --p batching (collecting up to p lines into one buffer before a single send_all call) is
  A8. [SPEC] [CHOICE] we flush the batch early whenever a round is about to end, so a
  partial batch at a round boundary is still sent as a short group, per A8's own words
  ("the short group is written as it stands").
- Deficit round robin itself (give each request an allowance of deficit+quantum, bank what's
  unused) is a named, well-known scheduling algorithm from networking, not something we
  invented. [STD] It is normally credited to Shreedhar and Varghese's 1995 paper on
  efficient fair queueing; the assignment's A15/A16 description matches the textbook
  algorithm closely, we just applied it to lines of a file instead of network packets.

How we actually checked correctness, not just "it compiled":
We built a file with known, exact line lengths (20, 20, 20, 80, 15, 15 bytes) and worked out
by hand what rr with Q=50 should do to it: round 1 sends the first two 20-byte lines (uses
40 of 50, forfeits 10), round 2 sends the next 20-byte line alone (forfeits 30, because the
next line is 80 bytes and doesn't fit), round 3 hits that 80-byte line as the first line of
a fresh round, which is bigger than Q, so A14 fires and it's sent whole, round 4 sends the
last two 15-byte lines and finishes. Predicted: 4 rounds, 40 forfeited bytes, 1 A14 firing.
Ran the real server against that file: got exactly 4 rounds, 40 forfeited bytes, 1 A14 firing,
and all 170 bytes arrived byte-for-byte correct. [CLAUDE assisted, we designed and verified
the trace] Ran the same file under drr: same 4 rounds (the deficit needs the same number of
rounds to grow past 80 bytes: 50, then 100, then it can finally send the 80-byte line), but
0 forfeited bytes throughout, since drr banks instead of discarding. This matches A29's whole
point, that rr and drr only differ once long lines are involved.
Also tested: sjf ordering (queued a 3 MB file to keep the one worker busy, then queued a
tiny and a mid-sized file behind it; the server's own start_ns timestamps in the CSV show
the smaller file was served first, once both were genuinely waiting), and PUT under rr with
a 130-byte body and Q=50 (exactly 3 rounds of 50, 50, 30 bytes, zero forfeiture, stored bytes
matched the uploaded bytes exactly).

Likely viva questions:
- Why does A14 only check against Q and not against the round's current remaining allowance?
  Because A14's own wording says "longer than the whole quantum Q", and it only matters for
  rr where allowance is always exactly Q at the start of a round anyway.
- Why doesn't drr have an A14-style force-send? A16 says so directly, the deficit is
  guaranteed to eventually cover any line, since it only grows, so there's no starvation risk
  that A14 is defending against.
- What happens to a request's deficit if it finishes on the exact round that would have
  overflowed? We simply never write anything to req->deficit once serve_get_round returns
  true (done), and the Request object is deleted right after, so the leftover deficit is
  irrelevant. This matches A15's "discarded when the request leaves the system."
- Why is rounds incremented once per queue.pop(), not once per successful send? Because A23
  defines rounds as "the number of times the request was scheduled", i.e. how many times a
  worker picked it up, which is exactly once per pop.

- [ ] can explain

## 6. Client (src/client.cpp)

What it does: put (upload one local file), get (download one file into the current
directory), and load (the experiment driver: seed the server, then fire N requests across
several threads, closed loop).

Needed by: [SPEC] A2, A3, A4.

Where it comes from:
- Reuses net.h's send_all, recv_exact, read_header_line and the new connect_to. [CHOICE] We
  put connect_to in the shared net.cpp rather than duplicating socket code in client.cpp,
  since opening a TCP connection has nothing server-specific about it.
- base_name() strips everything up to the last '/', because A2 says the client sends only
  the base name on the wire regardless of where the local file actually lives. [SPEC]
- do_put reads the whole local file into memory before sending, since PUT's header needs
  the exact byte count up front (the protocol requires the count before the body). [SPEC]
  For the file sizes this assignment uses (up to about 150 KB), reading the whole thing into
  memory is simple and fast enough; a huge-file client would need to stream and compute the
  size with fseek/ftell first instead, but that is not needed here. [CHOICE]
- load's shared counter (std::atomic<long long>, each thread does
  issued.fetch_add(1) < total to grab the next request number) is a standard way to split
  a fixed amount of work across threads without a lock. [STD] Each thread's own loop is
  closed loop by construction: do_get/do_put don't return until the full reply (including
  the final OK/ERR) has arrived, so a thread can only ask for its next request number once
  its current one is completely finished, exactly what A4 asks for.
- [CLAUDE] first draft, then tested (below).

A concurrency bug we found and fixed while testing, not something that showed up by luck:
The very first version of the server named a PUT's temporary file only after the target
name (name + ".tmp"). Since fopen(path, "wb") truncates the file at the moment it is
opened, two clients PUTting the same filename at nearly the same time could truncate each
other's temp file mid-write, corrupting both transfers. We caught this by writing a stress
test: 6 clients PUT the exact same filename at once, each with a different, easily
recognizable byte pattern (all 0x01, all 0x02, and so on). Before the fix we did not even
get that far reliably; after including the request id in the temp file name
(name + "." + id + ".tmp", one unique file per request, only the final rename ever touches
the shared name), the same test produced a completely clean result every time, the final
file was an exact, uncorrupted copy from exactly one of the six writers, with no mixing of
byte values and no leftover .tmp files. [CLAUDE assisted in the fix, we designed the stress
test and read the result] Whichever request's rename() happens last simply becomes the
final content, which is the same "last writer wins" behavior any ordinary filesystem gives
you for concurrent writes to one name, so nothing about this is hidden or surprising, it is
just no longer capable of producing garbled bytes.

This also confirms something else we relied on rather than proved earlier: a GET that is
already reading a file keeps reading its own original version even if a PUT renames a new
file over that name partway through, since Linux keeps an already-open file descriptor
pointing at the old inode until it is closed. [MAN] This is standard POSIX open-file-
description behavior (see man 2 open, man 2 rename), not something we implemented
ourselves, it is a property of the filesystem that our design (open the file once, at
admission, and never reopen it mid-transfer) happens to depend on correctly.

How we tested it:
- A real client against the real server (not the earlier Python stand-in): put a file,
  get it back, diff matched exactly.
- get on a nonexistent file: correct ERR reason, and the client process exits with status 1,
  confirmed with $?.
- load with 3 workload files and --requests 60 across 8 threads: log showed "seeding 3
  files", then "issuing 60 requests", then "load done". The server's CSV had exactly 64
  lines (1 header + 3 seed PUTs + 60 timed requests), and the op column split roughly evenly
  between GET and PUT as A4 requires.
- The 6-way concurrent same-name PUT stress test described above.

Likely viva questions:
- Why does do_put read the whole file into memory instead of streaming it? Simplicity, and
  the workload files here are small; the tradeoff would only start to matter for files in
  the tens of megabytes or more.
- What happens if --requests is given to put or get? Rejected with a usage error, since
  CONTRACT.md and A3 both say --requests only makes sense for load.
- Why is the shared counter fetch_add(1) < total instead of a mutex-protected int? Both work,
  fetch_add is lock-free and slightly simpler to reason about for this one counter, there is
  no reason to bring in a full mutex for a single integer increment.

- [ ] can explain

## 7. Workload generator (scripts/make_workload.py)

What it does: builds the five files A27 asks for, three plain-text files at roughly 1 KB,
30 KB and 150 KB with ordinary 60 to 80 byte lines, and two more at the 30 KB and 150 KB
sizes that also contain occasional 6 to 10 KB lines, spaced every 20 to 40 short lines
rather than clustered together.

Needed by: [SPEC] A27 states both axes (size, and line length) directly: "size: at minimum
small, medium and large... line length: among those files, at least one of ordinary short
lines and at least one containing lines longer than Q."

Where it comes from:
- The five file names and target sizes are our own layout, agreed in notes/CONTRACT.md
  section 7 before writing any code, [CHOICE], so that the analysis script (Siddhesh's
  piece) can rely on fixed names instead of guessing which file is which.
- Why the long lines are spread through the file with 20 to 40 short lines between them,
  rather than one giant file of only long lines: [CHOICE], reasoned out from A29 itself.
  Forfeiture only happens when a line does not fit what's left of a round (A13); if every
  line in a file is longer than Q, each rr round would send zero full lines and hit the A14
  escape hatch every single time, so nothing would ever be left over to forfeit, and rr and
  drr would look identical on that file. Mixing short lines in first means most rounds do
  manage to send something before the long line breaks the round, which is exactly the
  situation A13 (ordinary forfeiture) and A14 (the escape hatch) are both written for. We
  confirmed this reasoning against the real server rather than just arguing it: see the
  sanity run below.
- Building lines out of real words (a short fixed list) instead of random bytes was our
  choice too, [CHOICE], purely so the files are inspectable by a human if something looks
  wrong, it has no effect on the scheduling logic, which only ever cares about byte counts.
- [CLAUDE] first draft, then checked against the real server (next paragraph).

How we checked it, not just eyeballed the sizes:
Ran the actual server with --sched rr --quantum 4096 against this generated workload,
driven by the actual client's load mode, 200 timed requests. Two things confirmed the
workload does what A27 intends: first, medium_long.txt and large_long.txt (the two files
with oversized lines) showed much higher forfeited_bytes totals than the plain short-line
files of the same size (large_long.txt: 716352 bytes forfeited vs large_short.txt: 17696),
which is exactly the separation A29 asks the report to discuss. Second, a14_fired was 423
over the whole run, confirming the escape hatch is actually being exercised many times, not
just theoretically possible. [CLAUDE assisted in reading these numbers, we chose what to
check for]

Likely viva questions:
- Why not just make one file entirely of long lines? Explained above: it would make every rr
  round hit A14 and never forfeit anything, hiding exactly the effect A29 wants shown.
- Why is the random seed fixed (SEED = 20260924)? So the same workload files are produced
  every time the script runs, on either of our machines, which matters since the report's
  numbers need to describe one specific, reproducible workload, not a different one on
  every regeneration.
- What decides where medium ends and large begins in the size-class tables? Our own choice,
  written down in notes/CONTRACT.md section 7: small under 5 KB, medium 5 to 60 KB, large
  above 60 KB, chosen so each of the five files falls unambiguously into one class.

- [ ] can explain

## 8. Experiment runner (scripts/run_experiments.py) and config_t1.json

What it does: drives the six required runs from A28 automatically instead of us typing
eight commands by hand per policy. For each run it starts the server with the right
--sched, --quantum (only for rr/drr), --file and --config, waits until the server is
actually accepting connections (not just "the process started"), runs
./client load workload --requests N against it, sends SIGINT, waits for the server to shut
down cleanly, and saves the CSV and the server's console output under results/.

Needed by: [SPEC] A28's exact run list (fcfs, sjf, rr, drr at the reference config, plus
fcfs and rr again at server_threads = 1), and A26 (graceful shutdown via SIGINT).

Where it comes from:
- config_t1.json is config.json with server_threads changed from 4 to 1, everything else
  identical. [SPEC] A28 names this exact variation ("fcfs and rr once more at
  server_threads = 1"). Keeping it as a second checked-in file rather than generating it on
  the fly was our choice, [CHOICE], so both of us and the runner script all point at one
  fixed, inspectable file instead of a value buried in a script argument.
- Polling for the port to accept a connection before starting the client, instead of a fixed
  sleep, is our own choice. [CHOICE] A fixed sleep is what we used in early manual testing
  and it worked, but it is really just guessing how fast the machine is; a real poll loop
  removes that guess and would also survive a much slower machine without needing to be
  retuned. Same idea in reverse after shutdown, polling until the port is free again before
  starting the next run.
- Q = 4096 is read from a single constant, matching the value stated in
  notes/CONTRACT.md section 7, which we chose during the design discussion, [CHOICE], not
  something A27 hands us, it only says "choose Q in the range 2 to 16 KB... and state the
  value you used."
- [CLAUDE] first draft, then run for real (below), not just read over.

How we checked it, with real numbers, not just "the script exits 0":
Ran all six full-size runs (1000 requests each) in one sitting in our own sandbox, purely
to validate the pipeline, not as the numbers for the report (A28 requires the six runs to
happen on one machine, so the real report numbers have to come from Suraj's or Siddhesh's
own laptop, not from a Claude sandbox). Every run produced exactly 1005 CSV rows (5 seed
PUTs plus 1000 timed requests), confirming the seeding and the shared-counter loop in load
mode both behave correctly under sustained load, not just the short manual tests from
earlier sections. Then, as a sanity check on the numbers themselves rather than just the
row counts, we computed each run's waiting-time p50 and p99 (nearest rank, matching A22) and
throughput (matching A20) directly from the CSVs. The results matched scheduling theory
exactly: sjf_t4 had the lowest p50 (1.4 ms) of any t4 run, since small requests jump the
queue, but the highest p99 (31.9 ms), a direct, measured instance of the starvation A11
predicts. rr_t4 and drr_t4 both had far lower p50 and p99 than fcfs_t4 or sjf_t4, since
chopping large transfers into quantum-sized pieces stops a small request from ever waiting
behind one huge one in full. rr_t1 kept a similarly low p99 relative to fcfs_t1 even with
only one worker thread, matching A28's own stated reason for including that pair of runs:
"rr still preempts with a single worker, which separates scheduling from parallelism."
[CLAUDE assisted in writing the quick analysis snippet used for this check, we chose what to
compute and read the results] None of this is the final report data, but it confirms the
whole chain, workload, server, client, scheduler, CSV, all agree with each other and with
the theory before either of us spends real time on the actual submission runs.

results/store_<run>/ directories (the server's working copy of uploaded/served files during
a run) are gitignored, they are not part of any deliverable, only the CSV and the log per
run matter and those are what deliverable 5 in A.9 asks us to keep.

Likely viva questions:
- Why SIGINT and not just killing the server process? Because A26 requires a graceful
  shutdown, the server needs the chance to drain admitted requests, print the summary, and
  write the CSV, none of which happens on SIGKILL.
- What would happen if you ran two of these six with different Q values by mistake? The
  rr-vs-drr and the forfeiture numbers in the report would no longer be comparable to each
  other, which is exactly why Q lives in one place in the script instead of being typed
  separately for each run.
- Why does the script wait for the port to close after shutdown instead of just moving on
  immediately? SO_REUSEADDR (A26) allows an immediate rebind even if the old socket is
  still in TIME_WAIT, but the OS still needs a moment to actually release the port after the
  process exits; polling avoids a rare race where the next run's server fails to bind.

- [ ] can explain
