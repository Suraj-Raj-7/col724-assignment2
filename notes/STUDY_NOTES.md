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

## 9. Analysis script (to be filled)

## 10. Experiments and report (to be filled)

## 11. Part B (to be filled)

## Files that must not go into the submission

notes/ (this folder), docs/, .git, build/, compiled binaries (server, client), store/,
scratch CSVs outside results/. The final list is confirmed when the package script is written.
