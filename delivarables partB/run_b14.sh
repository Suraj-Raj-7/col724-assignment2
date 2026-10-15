#!/usr/bin/env bash
# run_b14.sh — B14: Fault-injection experiment
#
# While requests are in-flight, we kill one backend with kill -9.
# We measure:
#   (1) Time until the LB detects the failure (relative to health interval)
#   (2) Number of failed client requests and why they failed
#   (3) Time for the backend to recover and re-enter selection
#
# Assignment reference: B14, page 10.

set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

WORKLOAD_DIR="$ROOT/workload"
LOG_DIR="$ROOT/b14_results"
mkdir -p "$LOG_DIR"

HEALTH_INTERVAL_MS=1000   # must match config.json health_interval_ms
KILL_PORT=9003             # the backend we will kill
BACKGROUND_REQUESTS=500   # concurrent load while we kill

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; CYAN='\033[0;36m'; NC='\033[0m'
info()  { echo -e "${YELLOW}[B14]${NC} $1"; }
ok()    { echo -e "${GREEN}[OK]${NC}  $1"; }
fail()  { echo -e "${RED}[FAIL]${NC} $1"; }
sep()   { echo -e "${CYAN}──────────────────────────────────────────────────${NC}"; }

cleanup() {
    info "Cleaning up..."
    pkill -f "$ROOT/lb" 2>/dev/null || true
    bash "$ROOT/scripts/stop_backends.sh" 2>/dev/null || true
    # Restart all backends cleanly in case we killed one
    sleep 1
}
trap cleanup EXIT

# ── 0. Build ──────────────────────────────────────────────────────────────────
sep
info "Step 0: Build"
make -C "$ROOT" -s 2>&1
ok "Build OK"

# ── 1. Start backends ─────────────────────────────────────────────────────────
sep
info "Step 1: Starting 4 backends"
bash "$ROOT/scripts/start_backends.sh" --sched rr --quantum 4096
info "Waiting 3 s for backends to be ready..."
sleep 3
for port in 9001 9002 9003 9004; do
    reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 $port 2>/dev/null || true)
    info "  port $port: $reply"
done

# ── 2. Start LB ───────────────────────────────────────────────────────────────
sep
info "Step 2: Starting LB (least-conn)"
"$ROOT/lb" \
    --algo least-conn \
    --health-log "$LOG_DIR/health_b14.log" \
    > "$LOG_DIR/lb_b14.log" 2>&1 &
LB_PID=$!
info "LB started (pid $LB_PID)"
info "Waiting 3 s for LB health probes..."
sleep 3

reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 8000 2>/dev/null || true)
if [[ "$reply" == OK* ]]; then
    ok "LB is up: $reply"
else
    fail "LB not responding: $reply"
    exit 1
fi

# ── 3. Start background load ──────────────────────────────────────────────────
sep
info "Step 3: Starting background load ($BACKGROUND_REQUESTS requests)"
info "  Client will issue requests while we kill a backend mid-flight"

# Capture failed requests by piping stderr — client exits nonzero only if
# the overall load fails, but individual failures print to stderr.
"$ROOT/client" load "$WORKLOAD_DIR" \
    --requests "$BACKGROUND_REQUESTS" \
    --config "$ROOT/lb_client.json" \
    > "$LOG_DIR/client_stdout.log" 2> "$LOG_DIR/client_stderr.log" &
CLIENT_PID=$!
info "Client load running (pid $CLIENT_PID)"

# Give load a moment to get going before we kill the backend
sleep 1

# ── 4. Kill the backend ───────────────────────────────────────────────────────
sep
info "Step 4: Killing backend on port $KILL_PORT with kill -9"
BACKEND_PID=$(lsof -ti :$KILL_PORT 2>/dev/null | head -1 || true)
if [[ -z "$BACKEND_PID" ]]; then
    fail "Could not find PID for port $KILL_PORT. Aborting."
    exit 1
fi

KILL_TIME_MS=$(python3 -c "import time; print(int(time.time()*1000))")
kill -9 "$BACKEND_PID"
ok "Killed backend pid $BACKEND_PID on port $KILL_PORT at epoch_ms=$KILL_TIME_MS"

# ── 5. Wait for client to finish ──────────────────────────────────────────────
sep
info "Step 5: Waiting for client load to finish..."
wait $CLIENT_PID 2>/dev/null || true
LOAD_DONE_TIME_MS=$(python3 -c "import time; print(int(time.time()*1000))")
ok "Client load finished (epoch_ms=$LOAD_DONE_TIME_MS)"

# ── 6. Wait for LB health probe to detect the failure ────────────────────────
sep
info "Step 6: Waiting for LB to detect the failed backend (up to 3x health interval)"
MAX_WAIT=$(( HEALTH_INTERVAL_MS * 3 / 1000 + 1 ))
DETECTED=false
for i in $(seq 1 $MAX_WAIT); do
    sleep 1
    if grep -q ",down," "$LOG_DIR/health_b14.log" 2>/dev/null; then
        DETECTED=true
        DETECT_TIME_MS=$(grep ",down," "$LOG_DIR/health_b14.log" | head -1 | cut -d, -f1)
        DETECT_LAG_MS=$(( DETECT_TIME_MS - KILL_TIME_MS ))
        ok "Failure detected at epoch_ms=$DETECT_TIME_MS (lag=${DETECT_LAG_MS}ms)"
        ok "  Health interval is ${HEALTH_INTERVAL_MS}ms → lag ≈ $(( DETECT_LAG_MS / HEALTH_INTERVAL_MS )) probe cycle(s)"
        break
    fi
done
if [[ "$DETECTED" == "false" ]]; then
    fail "LB did not detect backend failure within ${MAX_WAIT}s"
fi

# ── 7. Count failed requests ──────────────────────────────────────────────────
sep
info "Step 7: Counting failed client requests"

FAILED_CONNECTS=$(grep -c "cannot connect" "$LOG_DIR/client_stderr.log" 2>/dev/null || echo 0)
FAILED_ERR=$(grep -c "ERR\|error:" "$LOG_DIR/client_stderr.log" 2>/dev/null || echo 0)
info "  Requests that got 'cannot connect': $FAILED_CONNECTS"
info "  Requests that got 'ERR/error': $FAILED_ERR"

# LB sends ERR to clients when it tries a backend that just died
BACKEND_ERR=$(grep -c "backend unavailable\|backend no response" "$LOG_DIR/client_stderr.log" 2>/dev/null || echo 0)
info "  Backend-unavailable failures: $BACKEND_ERR"

if [[ -s "$LOG_DIR/client_stderr.log" ]]; then
    info "  First 10 failure lines:"
    head -10 "$LOG_DIR/client_stderr.log" | sed 's/^/    /'
else
    info "  No failures in stderr (all requests may have succeeded or failures printed to stdout)"
fi

# ── 8. Verify LB continues serving requests after backend death ───────────────
sep
info "Step 8: Verifying LB continues serving after backend death"
echo "Fault injection test file" > /tmp/b14_test.txt
put_out=$("$ROOT/client" put /tmp/b14_test.txt --config "$ROOT/lb_client.json" 2>&1 || true)
if [[ "$put_out" == *"OK"* ]]; then
    ok "LB still serves requests with $KILL_PORT down: $put_out"
else
    fail "LB PUT failed: $put_out"
fi
rm -f /tmp/b14_test.txt

# ── 9. Restart the killed backend and measure recovery time ───────────────────
sep
info "Step 9: Restarting backend on port $KILL_PORT"
BNUM=$(( KILL_PORT - 9000 ))
cfg="$ROOT/scripts/backend${BNUM}.json"
logfile="$ROOT/backend${BNUM}.log"
RESTART_TIME_MS=$(python3 -c "import time; print(int(time.time()*1000))")
"$ROOT/server" --sched rr --quantum 4096 --file "$ROOT/workload" \
    --config "$cfg" \
    --metrics-out "$ROOT/backend${BNUM}_metrics.csv" \
    > "$logfile" 2>&1 &
RESTARTED_PID=$!
ok "Restarted backend $BNUM on port $KILL_PORT (pid $RESTARTED_PID)"

# Poll health log until we see the backend go healthy again
RECOVERED=false
for i in $(seq 1 10); do
    sleep 1
    # Look for a 'healthy' entry for this backend AFTER the restart time
    if python3 - <<PYEOF 2>/dev/null
import sys
bnum = $BNUM - 1  # health log uses 0-based index
restart_ms = $RESTART_TIME_MS
with open("$LOG_DIR/health_b14.log") as f:
    for line in f:
        parts = line.strip().split(',')
        if len(parts) < 3: continue
        try:
            ts = int(parts[0])
            idx = int(parts[1])
            status = parts[2]
        except Exception:
            continue
        if idx == bnum and status == 'healthy' and ts >= restart_ms:
            print(f"Probe at ts={ts}: backend {idx} is healthy (lag from restart: {ts-restart_ms}ms)")
            sys.exit(0)
sys.exit(1)
PYEOF
    then
        RECOVERY_TS=$(python3 -c "
bnum = $BNUM - 1
restart_ms = $RESTART_TIME_MS
with open('$LOG_DIR/health_b14.log') as f:
    for line in f:
        parts = line.strip().split(',')
        if len(parts)<3: continue
        try:
            ts,idx,status = int(parts[0]),int(parts[1]),parts[2]
        except Exception:
            continue
        if idx==bnum and status=='healthy' and ts>=restart_ms:
            print(ts); break
")
        RECOVERY_LAG_MS=$(( RECOVERY_TS - RESTART_TIME_MS ))
        ok "Backend $KILL_PORT re-entered selection at epoch_ms=$RECOVERY_TS"
        ok "  Recovery lag = ${RECOVERY_LAG_MS}ms (≈ $(python3 -c "print(round($RECOVERY_LAG_MS/$HEALTH_INTERVAL_MS,1))") probe cycle(s))"
        RECOVERED=true
        break
    fi
done
if [[ "$RECOVERED" == "false" ]]; then
    fail "Backend $KILL_PORT did not recover within 10 s"
fi

# ── 10. Stop LB and show final shutdown report ────────────────────────────────
sep
info "Step 10: Stopping LB"
kill -INT $LB_PID 2>/dev/null || true
sleep 2
grep -A 10 "shutdown report" "$LOG_DIR/lb_b14.log" || true

# ── Summary ───────────────────────────────────────────────────────────────────
sep
echo ""
echo "=== B14 Experiment Summary ==="
echo ""
echo "Health interval:          ${HEALTH_INTERVAL_MS} ms"
echo "Killed backend:           port $KILL_PORT"
if [[ "$DETECTED" == "true" ]]; then
    echo "Detection lag:            ${DETECT_LAG_MS} ms (probe fires every ${HEALTH_INTERVAL_MS}ms)"
    echo "  → worst-case lag = 1 health interval (${HEALTH_INTERVAL_MS}ms)"
fi
echo ""
echo "Failed client requests:   $FAILED_ERR"
echo "  Why: The LB may have dispatched a request to the dying backend"
echo "       between the last successful probe and the moment kill -9 landed."
echo "       The LB detects failure only at the next probe; requests in that"
echo "       window get 'ERR backend unavailable' or a connection-reset reply."
echo ""
echo "Recovery time:            ${RECOVERY_LAG_MS:-N/A} ms"
echo "  Why: The backend must start listening and pass a health probe."
echo "       Recovery lag ≈ 1 health interval (probe fires every ${HEALTH_INTERVAL_MS}ms)."
echo ""
echo "To achieve zero failed requests:"
echo "  (1) Reduce health_interval_ms (tighter probe cycle)."
echo "  (2) Add circuit-breaker logic: mark backend unhealthy on first"
echo "      failed connection attempt, before the next probe fires."
echo "  (3) Retry failed requests on another healthy backend."
echo ""
echo "Results and logs written to: $LOG_DIR/"
echo "  health_b14.log  — all probe results"
echo "  lb_b14.log      — LB stdout (shutdown report)"
echo "  client_stderr.log — failed request messages"
