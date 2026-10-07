# COL724 Assignment 2

Team: Suraj Raj (2026MCS2801) and Siddhesh Pohare (2026MCS2257).

## Building

```
make
```

Requires g++ with C++17 support and POSIX threads. Produces `./server`, `./client`, and `./lb`.

```
make clean
```

## Running the server (Part A)

```
./server --sched <policy> [--quantum <Q>] --file <dir> [--p <N>] [--config <path>] [--metrics-out <path>]
```

| Flag | Required | Meaning |
|---|---|---|
| `--sched` | yes | Scheduling policy: `fcfs`, `sjf`, `rr`, or `drr`. |
| `--quantum Q` | yes for rr/drr, rejected for fcfs/sjf | Byte allowance per scheduling round. |
| `--file dir` | yes | Directory the server reads from and writes into. Must exist. |
| `--p N` | no | Batch up to N whole lines into a single write call. Default 1. |
| `--config path` | no | Config file to read. Default `config.json`. |
| `--metrics-out path` | no | Where to write the per-request CSV on shutdown. Default `metrics.csv`. |

Example:

```
mkdir -p store
./server --sched rr --quantum 4096 --file store
```

On SIGINT or SIGTERM the server stops accepting, finishes requests already admitted, prints an aggregate summary to stdout, and writes the CSV.

## Running the Load Balancer (Part B)

The load balancer forwards requests to multiple backends according to a scheduling algorithm.

```
./lb [--config <path>] [--algo least-queue|least-conn] [--health-log <path>]
```

| Flag | Required | Meaning |
|---|---|---|
| `--config path` | no | Config file to read. Default `config.json`. |
| `--algo algo` | no | Routing algorithm: `least-queue` or `least-conn`. Default is `least-conn`. |
| `--health-log path` | no | Where to log health check events in CSV format. Default `health.log`. |

**Helper scripts** are provided to start and stop the backend servers easily:
```
./scripts/start_backends.sh --sched rr --quantum 4096
./scripts/stop_backends.sh
```

## Running the client

```
./client put <local-path> [--config <path>]
./client get <name>       [--config <path>]
./client load <workload-dir> --requests <N> [--config <path>]
```

`put` uploads a local file. Only the base name travels on the wire.

`get` downloads a file from the server by its stored name, writing it into the current directory.

`load` seeds the server by uploading every file in the workload directory once, then issues N requests across `client_threads` concurrent threads (from the config). Each request picks a file at random and does a GET or PUT with equal probability. Load generation is closed-loop: each thread waits for a complete response before taking the next request.

`--requests` is required for `load` and rejected for `put` and `get`.

*Note*: For Part B, you can run the client against the load balancer by providing a client config that points to the LB's port (e.g. `--config lb_client.json`).

## Config file

The server, client, and load balancer read `config.json`. An example configuration:

```json
{
  "server": {
    "ip": "127.0.0.1",
    "port": 9000,
    "server_threads": 4,
    "client_threads": 8
  },
  "load_balancer": {
    "ip": "127.0.0.1",
    "port": 8000,
    "health_interval_ms": 1000,
    "backends": [
      { "ip": "127.0.0.1", "port": 9001 },
      { "ip": "127.0.0.1", "port": 9002 },
      { "ip": "127.0.0.1", "port": 9003 },
      { "ip": "127.0.0.1", "port": 9004 }
    ]
  }
}
```

| Field | Meaning |
|---|---|
| `server.ip` | IPv4 address the server binds to. |
| `server.port` | Port the server listens on. Range 1 to 65535. |
| `server_threads` | Number of worker threads that serve from the queue. Range 1 to 1024. |
| `client_threads` | Number of concurrent threads the load client spawns. Range 1 to 1024. |
| `load_balancer.health_interval_ms` | Interval between health checks in milliseconds. |
| `load_balancer.backends` | Exact list of 4 backends the LB will forward traffic to. |

Any missing field, wrong type, or out-of-range value causes the program to print an error naming the field and exit with status 1.

## Design choices

**Quantum (Q)**: 4096 bytes for all rr and drr runs.

**Header timeout**: 2 seconds, applied with `SO_RCVTIMEO` on the accepted socket. A client that connects and then sends nothing is dropped after 2 seconds without a reply.

**A14 (oversized line)**: the force-send applies only when the oversized line is the first line of a fresh round. If a long line appears in the middle of a round, the round ends normally (the short group is sent, the allowance is forfeited or banked), and the long line becomes the first line of the next round, where A14 fires if needed.

**PUT temp files**: a PUT body is written to a file named `<target>.<request_id>.tmp` and renamed over the target once the full body has arrived. Two concurrent PUTs of the same filename therefore never truncate each other mid-write.

**SJF sort key**: `(declared_bytes, request_id)`. Ties are broken by admission order, so two requests of the same declared size are served first come first served among themselves.

**GET file descriptor**: opened once at admission and kept open across rounds. A PUT that renames a new file over the same name during a GET does not affect the ongoing GET, because Linux keeps an already-open file descriptor pointing at the old inode until it is closed.

**ERR requests**: not written to the CSV. HEALTH probes are also not written to the CSV.

**send and recv looping**: both `send()` and `recv()` are always wrapped in a loop that retries until the requested byte count has moved. `MSG_NOSIGNAL` is set on every `send()` so a closed client socket raises EAGAIN rather than delivering SIGPIPE to the process.

**LB Health Checks (Part B)**: Probes are conducted on a separate thread for each backend, ensuring they run independently and do not block the main connection threads. If a backend cannot be reached, the probe thread marks it unhealthy immediately.

**LB Least-Queue Algo (Part B)**: The LB relies on the queue depth returned by the most recent health check. It does not poll the backend during an incoming request to save latency, though the value might be slightly stale between intervals.

## Reproducing the experiments

Generate the workload files (already present in `workload/`, only needed if you delete them):

```
python3 scripts/make_workload.py
```

Run all six experiments (writes CSVs and logs to `results/`):

```
python3 scripts/run_experiments.py
```

Requires the server and client binaries to exist (`make` first). The runner starts and stops the server for each run, polls for readiness rather than sleeping, and saves `results/<run>.csv` and `results/<run>.log` per run.

Compute statistics and generate plots:

```
python3 scripts/analyze.py
```

Reads `results/*.csv` and `results/*.log`, prints tables to stdout, saves plots to `plots/`.

## Wire protocol (summary)

Requests: `GET <name>\n`, `PUT <name> <bytes>\n`, `HEALTH\n`.

Replies: `OK <n>\n` or `ERR <reason>\n`.

One request per connection. The server closes after its last byte. Byte counts include the `\n` of every line. Names may not contain `/` and may not be `.` or `..`.

## Files not in the submission

`notes/`, `docs/`, `.git`, `build/`, the compiled `server`, `client`, and `lb` binaries, and any `results/store_*` or `results/downloads_*` scratch folders that appear while running experiments.

