#!/usr/bin/env bash
# run_b13.sh — B13: Slow-backend experiment
#
# Setup:
#   backend 1 (port 9001): server_threads=1  ← deliberately slow
#   backends 2-4 (ports 9002-9004): server_threads=4  ← fast
#
# We run the Part A workload (1000 requests, 8 client threads) through the LB
# using (1) least-conn, then (2) least-queue.
# The LB shutdown report shows per-backend request counts.
#
# Assignment reference: B13, page 10.

set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

WORKLOAD_DIR="$ROOT/workload"
REQUESTS=1000
CLIENT_THREADS=8   # set in lb_client.json
HEALTH_INTERVAL_MS=1000
LOG_DIR="$ROOT/b13_results"
mkdir -p "$LOG_DIR"

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; CYAN='\033[0;36m'; NC='\033[0m'
info()  { echo -e "${YELLOW}[B13]${NC} $1"; }
ok()    { echo -e "${GREEN}[OK]${NC}  $1"; }
error() { echo -e "${RED}[ERR]${NC} $1"; }
sep()   { echo -e "${CYAN}──────────────────────────────────────────────────${NC}"; }

cleanup() {
    info "Stopping all backends and LB..."
    pkill -f "$ROOT/lb"      2>/dev/null || true
    bash "$ROOT/scripts/stop_backends.sh" 2>/dev/null || true
    sleep 1
}
trap cleanup EXIT

# ── 0. Build ──────────────────────────────────────────────────────────────────
sep
info "Step 0: Build"
make -C "$ROOT" -s 2>&1
ok "Build OK"

# ── 1. Verify slow-backend config ─────────────────────────────────────────────
sep
info "Step 1: Backend configuration"
T1=$(python3 -c "import json,sys; d=json.load(open('$ROOT/scripts/backend1.json')); print(d['server']['server_threads'])")
info "  backend 1 (port 9001): server_threads=$T1  ← slow"
for i in 2 3 4; do
    Ti=$(python3 -c "import json,sys; d=json.load(open('$ROOT/scripts/backend${i}.json')); print(d['server']['server_threads'])")
    info "  backend $i (port 900$i): server_threads=$Ti"
done
if [[ "$T1" != "1" ]]; then
    error "backend1.json must have server_threads=1. Please fix it."
    exit 1
fi
ok "Config verified: backend 1 is slow (1 thread), backends 2-4 are fast (4 threads)"

# ── 2. Start backends (RR scheduling so we can observe queue buildup) ──────────
sep
info "Step 2: Starting backends (sched=rr, quantum=4096)"
bash "$ROOT/scripts/start_backends.sh" --sched rr --quantum 4096
info "Waiting 3 s for backends to be ready..."
sleep 3
for port in 9001 9002 9003 9004; do
    reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 $port 2>/dev/null || true)
    info "  port $port health: $reply"
done

# ══════════════════════════════════════════════════════════════════════════════
# RUN A: least-conn
# ══════════════════════════════════════════════════════════════════════════════
sep
info "Run A: least-conn ($REQUESTS requests, $CLIENT_THREADS client threads)"
info "  Health interval: ${HEALTH_INTERVAL_MS} ms"
info "  least-conn tracks real-time in-flight count → reacts immediately to slowdowns"

"$ROOT/lb" \
    --algo least-conn \
    --health-log "$LOG_DIR/health_lc.log" \
    > "$LOG_DIR/lb_lc.log" 2>&1 &
LB_PID=$!
info "LB (least-conn) started (pid $LB_PID), waiting for first health probes..."
sleep 2

info "Running $REQUESTS requests via client load..."
"$ROOT/client" load "$WORKLOAD_DIR" \
    --requests "$REQUESTS" \
    --config "$ROOT/lb_client.json" 2>&1 | tail -3

info "Stopping LB (least-conn)..."
kill -INT $LB_PID 2>/dev/null || true
sleep 2

# Parse shutdown report
echo ""
info "=== least-conn per-backend results ==="
grep -A 10 "shutdown report" "$LOG_DIR/lb_lc.log" | tee "$LOG_DIR/lc_report.txt"

# Extract counts and compute fractions
TOTAL_LC=$(grep "total:" "$LOG_DIR/lb_lc.log" | awk '{print $2}')
echo ""
info "Fraction of requests per backend (least-conn, total=$TOTAL_LC):"
for i in 0 1 2 3; do
    port=$((9001 + i))
    count=$(grep "backend $i" "$LOG_DIR/lb_lc.log" | grep -oP '\d+ requests' | grep -oP '\d+' || echo 0)
    if [[ -n "$TOTAL_LC" && "$TOTAL_LC" -gt 0 ]]; then
        frac=$(python3 -c "print(f'  backend {$i} (port {$port}, threads={\"1\" if $i==0 else \"4\"}): {$count}/{$TOTAL_LC} = {$count/$TOTAL_LC*100:.1f}%')")
        echo "$frac" | tee -a "$LOG_DIR/lc_report.txt"
    fi
done

# ══════════════════════════════════════════════════════════════════════════════
# RUN B: least-queue
# ══════════════════════════════════════════════════════════════════════════════
sep
info "Run B: least-queue ($REQUESTS requests, $CLIENT_THREADS client threads)"
info "  least-queue uses last probe snapshot (stale by up to ${HEALTH_INTERVAL_MS}ms)"
info "  During the probe gap, a slow backend looks as empty as a fast one"

"$ROOT/lb" \
    --algo least-queue \
    --health-log "$LOG_DIR/health_lq.log" \
    > "$LOG_DIR/lb_lq.log" 2>&1 &
LB_PID=$!
info "LB (least-queue) started (pid $LB_PID), waiting for first health probes..."
sleep 2

info "Running $REQUESTS requests via client load..."
"$ROOT/client" load "$WORKLOAD_DIR" \
    --requests "$REQUESTS" \
    --config "$ROOT/lb_client.json" 2>&1 | tail -3

info "Stopping LB (least-queue)..."
kill -INT $LB_PID 2>/dev/null || true
sleep 2

# Parse shutdown report
echo ""
info "=== least-queue per-backend results ==="
grep -A 10 "shutdown report" "$LOG_DIR/lb_lq.log" | tee "$LOG_DIR/lq_report.txt"

TOTAL_LQ=$(grep "total:" "$LOG_DIR/lb_lq.log" | awk '{print $2}')
echo ""
info "Fraction of requests per backend (least-queue, total=$TOTAL_LQ):"
for i in 0 1 2 3; do
    port=$((9001 + i))
    count=$(grep "backend $i" "$LOG_DIR/lb_lq.log" | grep -oP '\d+ requests' | grep -oP '\d+' || echo 0)
    if [[ -n "$TOTAL_LQ" && "$TOTAL_LQ" -gt 0 ]]; then
        frac=$(python3 -c "print(f'  backend {$i} (port {$port}, threads={\"1\" if $i==0 else \"4\"}): {$count}/{$TOTAL_LQ} = {$count/$TOTAL_LQ*100:.1f}%')")
        echo "$frac" | tee -a "$LOG_DIR/lq_report.txt"
    fi
done

# ══════════════════════════════════════════════════════════════════════════════
# Summary
# ══════════════════════════════════════════════════════════════════════════════
sep
info "=== B13 Experiment Summary ==="
echo ""
echo "Slow backend: port 9001 (server_threads=1)"
echo "Fast backends: ports 9002-9004 (server_threads=4 each)"
echo ""
echo "least-conn distribution:"
grep -E "backend [0-9]|total:" "$LOG_DIR/lb_lc.log" | grep -v "^--" || true
echo ""
echo "least-queue distribution:"
grep -E "backend [0-9]|total:" "$LOG_DIR/lb_lq.log" | grep -v "^--" || true
echo ""
echo "Results written to: $LOG_DIR/"
echo ""
echo "=== Analysis (B13) ==="
cat <<'EOF'

least-conn behavior with a slow backend:
  The in-flight counter for backend 0 (9001, 1 thread) rises faster than
  for backends 1-3 (4 threads), because its single thread cannot drain
  the queue as quickly. least-conn sees this in real time and diverts
  new requests away from backend 0 after a few early assignments.
  Backend 0 should receive significantly fewer requests than the others.
  Between health probes this reaction is immediate — no probe latency.

least-queue behavior with a slow backend:
  queue_depth is updated only once per health interval (1 s).
  Within each 1-second window the LB uses a stale depth snapshot.
  If the workload burst fits within one probe window, backend 0 may
  temporarily appear just as lightly loaded as the fast ones (depth=0
  at probe time if the queue was empty), and gets a proportional share.
  Once probe data shows a higher depth, traffic shifts — but by then
  the slow backend has already queued many requests.
  This is the key trade-off: least-queue may overload a slow backend
  between probes; least-conn avoids this because it reacts immediately.

EOF
info "B13 complete. Logs in $LOG_DIR/"
