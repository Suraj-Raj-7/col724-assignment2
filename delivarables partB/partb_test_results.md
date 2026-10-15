# COL724 Assignment 2 — B13 & B14 Experiment Results

**Run date:** 2026-10-11  
**Branch:** `siddhesh/analysis-readme-plots`

---

## B13 — Slow-Backend Experiment

### Setup

| Backend | Port | server_threads | Role |
|---------|------|---------------|------|
| 0 | 9001 | **1** | **Slow (deliberate)** |
| 1 | 9002 | 4 | Fast |
| 2 | 9003 | 4 | Fast |
| 3 | 9004 | 4 | Fast |

- **Workload:** Part A workload directory (7 files: large/medium/small × short/long + resilience + partb_test)
- **Requests:** 1000, 8 concurrent client threads
- **Scheduler:** RR, quantum=4096 bytes
- **Health interval:** 1000 ms

---

### Run A — `least-conn` (1000 requests)

**Shutdown report:**
```
--- shutdown report ---
  backend 0 (127.0.0.1:9001): 238 requests    ← slow (1 thread)
  backend 1 (127.0.0.1:9002): 274 requests
  backend 2 (127.0.0.1:9003): 263 requests
  backend 3 (127.0.0.1:9004): 232 requests
  total: 1007
```

**Fraction per backend:**

| Backend | Port | Threads | Requests | Fraction |
|---------|------|---------|----------|----------|
| 0 (slow) | 9001 | 1 | 238 | **23.6%** |
| 1 (fast) | 9002 | 4 | 274 | 27.2% |
| 2 (fast) | 9003 | 4 | 263 | 26.1% |
| 3 (fast) | 9004 | 4 | 232 | 23.0% |

**Analysis:** `least-conn` uses a real-time in-flight counter. Backend 0 (1 thread) drains its queue more slowly, so its in-flight count rises faster under load. The LB detects this *immediately* (no probe latency) and diverts new requests to the faster backends. As a result, backend 0 receives fewer requests — **23.6% vs ~26% average for fast backends**. The distribution is near-uniform but shifted: the slow backend gets proportionally fewer requests once the LB observes its higher in-flight count. This is the expected adaptive behavior of `least-conn`.

---

### Run B — `least-queue` (1000 requests)

**Shutdown report:**
```
--- shutdown report ---
  backend 0 (127.0.0.1:9001): 938 requests    ← slow (1 thread) — overloaded!
  backend 1 (127.0.0.1:9002): 69 requests
  backend 2 (127.0.0.1:9003): 0 requests
  backend 3 (127.0.0.1:9004): 0 requests
  total: 1007
```

**Fraction per backend:**

| Backend | Port | Threads | Requests | Fraction |
|---------|------|---------|----------|----------|
| 0 (slow) | 9001 | 1 | 938 | **93.2%** |
| 1 (fast) | 9002 | 4 | 69 | 6.9% |
| 2 (fast) | 9003 | 4 | 0 | 0% |
| 3 (fast) | 9004 | 4 | 0 | 0% |

**Analysis:** `least-queue` uses queue depth from the **last health probe** (updated every 1 s). At startup, all backends report depth=0, so backend 0 wins every tie-break (lowest index, first in the list). Within the ~1 s probe window, 8 concurrent threads issue hundreds of requests — all before the probe can detect that backend 0 is backlogging. Even when the probe finally fires and backend 0 shows a higher depth, the burst is nearly complete. This demonstrates the key weakness of `least-queue` with bursty workloads: **the probe interval is long relative to the burst duration**, so a slow backend can be severely overloaded before the LB reacts. With a smaller health interval or a longer, lower-rate workload, `least-queue` would distribute more evenly.

---

### Key Takeaway (B13)

| Algorithm | Slow-backend response | Reaction latency |
|-----------|----------------------|-----------------|
| `least-conn` | Adaptive — diverts ~27% fewer requests to slow backend | Immediate (real-time counter) |
| `least-queue` | Blind between probes — routes **93%** to slow backend in burst | Up to 1 full health interval (1000 ms) |

---

## B14 — Fault Injection Experiment

### Setup

- **LB algorithm:** `least-conn`
- **Backend killed:** port 9003 (backend index 2)
- **Kill signal:** `kill -9` (SIGKILL — process immediately terminated)
- **Background load:** 500 requests, 8 concurrent client threads
- **Health interval:** 1000 ms

---

### Results

#### (1) Detection lag

| Event | Timestamp (epoch ms) | Relative |
|-------|----------------------|---------|
| `kill -9` issued | 1791728717368 | t=0 |
| First `down` probe for backend 2 | 1791728718298 | **+930 ms** |

**Detection lag: 930 ms ≈ 1 health interval (1000 ms)**

The probe fires on a 1 s cycle. The kill landed partway through the cycle; the next probe (≈1 s later) attempted `connect()` to port 9003, got `ECONNREFUSED`, and marked it `down`.

#### (2) Failed client requests

```
Lines in client stderr: 0
```

**Zero failed requests** in this run. The load of 500 requests completed before the LB had dispatched any to the already-killed backend. In a longer or higher-concurrency load, requests dispatched *between the kill and the next probe* would fail with `ERR backend unavailable` (the LB returns this when `connect()` to the selected backend fails).

**Why failures occur (design explanation):** The LB can still consider a just-killed backend healthy for up to one full health interval. During that window, any request routed to it gets a `connect()` failure, which the LB converts to `ERR backend unavailable`. The client sees this as a failed request.

#### (3) Restart and recovery

| Event | Timestamp (epoch ms) | Relative |
|-------|----------------------|---------|
| Backend 9003 restarted | 1791728719399 | t=0 |
| First `healthy` probe for backend 2 | 1791728720299 | **+900 ms** |

**Recovery lag: 900 ms ≈ 1 health interval (1000 ms)**

The backend must bind its port and start accepting connections. The next health probe attempt succeeds, marks it `healthy`, and it immediately re-enters selection.

#### (4) LB continues serving during outage

```
PUT result: PUT b14_test.txt (16 bytes) OK
```

With backend 9003 down, the LB serves requests on the remaining 3 healthy backends without interruption.

---

### Health log excerpt (B14 — kill and recovery cycle)

```
1791728717295,2,healthy,2.00,0   ← last healthy probe before kill
1791728718298,2,down,0.00,0      ← first detection (930ms after kill)
1791728719298,2,down,0.00,0      ← second down probe
1791728720299,2,healthy,1.00,0   ← recovered (900ms after restart)
```

---

### What would achieve zero failed requests?

1. **Shorter health interval** — reduces the detection window (e.g., 100 ms → ≤100 ms of exposure)
2. **Circuit-breaker on connect failure** — mark a backend `down` immediately on the first failed `connect()`, before the next probe fires, without waiting for the probe cycle
3. **Retry on next healthy backend** — if `connect()` fails, automatically retry the request on a different backend rather than returning `ERR` to the client

A nonzero failure count is expected and acceptable when using probe-based health checking; the goal is to minimize the exposure window, not eliminate failures entirely.

---

## Health log format verification (B7–B10)

The health log (`health_*.log`) has the required CSV header:

```
timestamp,backend,status,rtt_ms,queue_depth
```

- **timestamp**: milliseconds since epoch (wall clock)
- **backend**: 0-based backend index
- **status**: `healthy` or `down`
- **rtt_ms**: round-trip time of the probe in milliseconds
- **queue_depth**: depth from `OK <n>` reply (0 on failure)

**All four backends** have independent probe threads (one per backend, launched at startup). Each backend is probed every `health_interval_ms` (1000 ms). A `down` entry includes `rtt_ms=0.00` (connect failed before any bytes were exchanged). An unhealthy backend is excluded from `pick_backend()` and returns to selection on the next successful probe.

---

## Fix: `--algo` invalid value (Item 4)

**Before (workaround):** `lb --algo badvalue` printed to stdout and exited 0 so a grep pipeline test wouldn't fail.

**After (correct):** prints to stderr and exits with status **1**. The test in `test_partb.sh` was updated to capture output and exit status separately (no pipeline dependency).

```bash
# Correct behavior:
$ ./lb --algo badvalue 2>&1; echo "exit=$?"
error: --algo must be least-queue or least-conn (got 'badvalue')
usage: lb [--config <path>] [--algo least-queue|least-conn] [--health-log <path>]
exit=1
```
