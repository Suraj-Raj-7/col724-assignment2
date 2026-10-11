#!/usr/bin/env bash
# test_partb.sh — comprehensive end-to-end test for Part B (Load Balancer)
# Run from the project root: bash test_partb.sh 2>&1 | tee partb_test.log

set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LOG="$ROOT/partb_test.log"
PASS=0; FAIL=0

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; NC='\033[0m'

pass() { echo -e "${GREEN}[PASS]${NC} $1"; PASS=$((PASS+1)); }
fail() { echo -e "${RED}[FAIL]${NC} $1"; FAIL=$((FAIL+1)); }
info() { echo -e "${YELLOW}[INFO]${NC} $1"; }

cleanup() {
    info "Cleaning up..."
    bash "$ROOT/scripts/stop_backends.sh" 2>/dev/null || true
    pkill -f "$ROOT/lb" 2>/dev/null || true
    sleep 1
}
trap cleanup EXIT

# ──────────────────────────────────────────────────────
# 0. Build
# ──────────────────────────────────────────────────────
info "=== Test 0: Build check ==="
if [[ -x "$ROOT/server" && -x "$ROOT/client" && -x "$ROOT/lb" ]]; then
    pass "All binaries (server, client, lb) exist and are executable"
else
    echo "Missing binary — running make..."
    make -C "$ROOT" 2>&1
    [[ -x "$ROOT/lb" ]] && pass "Build succeeded" || { fail "Build failed"; exit 1; }
fi

# ──────────────────────────────────────────────────────
# 1. Start 4 backends
# ──────────────────────────────────────────────────────
info ""
info "=== Test 1: Start 4 backend servers (ports 9001-9004) ==="
bash "$ROOT/scripts/start_backends.sh" --sched rr --quantum 4096 2>&1
info "Waiting for backends to be ready..."
sleep 3

ALL_UP=true
for port in 9001 9002 9003 9004; do
    reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 $port 2>/dev/null || true)
    if [[ "$reply" == OK* ]]; then
        pass "Backend port $port responds: $reply"
    else
        fail "Backend port $port not responding (got: '$reply')"
        ALL_UP=false
    fi
done

# ──────────────────────────────────────────────────────
# 2. Start LB (least-conn)
# ──────────────────────────────────────────────────────
info ""
info "=== Test 2: Start LB (least-conn) on port 8000 ==="
"$ROOT/lb" --algo least-conn --health-log "$ROOT/health_lc.log" > "$ROOT/lb_lc.log" 2>&1 &
LB_PID=$!
info "LB started (pid $LB_PID)"
sleep 3  # wait for first health probes

reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 8000 2>/dev/null || true)
if [[ "$reply" == OK* ]]; then
    pass "LB (least-conn) HEALTH probe returns: $reply"
else
    fail "LB HEALTH probe failed (got: '$reply')"
fi

# ──────────────────────────────────────────────────────
# 3. PUT then GET via LB
# ──────────────────────────────────────────────────────
info ""
info "=== Test 3: PUT and GET a file via LB ==="
echo "Hello from Part B test!" > /tmp/partb_test_file.txt
put_out=$("$ROOT/client" put /tmp/partb_test_file.txt --config "$ROOT/lb_client.json" 2>&1 || true)
info "PUT output: $put_out"
if [[ "$put_out" == *"OK"* ]]; then
    pass "PUT via LB succeeded"
else
    fail "PUT via LB failed: $put_out"
fi

get_out=$("$ROOT/client" get partb_test_file.txt --config "$ROOT/lb_client.json" 2>&1 || true)
info "GET output: $get_out"
if [[ -f "partb_test_file.txt" ]]; then
    content=$(cat partb_test_file.txt)
    if [[ "$content" == "Hello from Part B test!" ]]; then
        pass "GET via LB succeeded: content matches"
    else
        fail "GET via LB: content mismatch. Got: '$content'"
    fi
    rm -f partb_test_file.txt
else
    fail "GET via LB: downloaded file not found"
fi

# ──────────────────────────────────────────────────────
# 4. Load test via LB (least-conn)
# ──────────────────────────────────────────────────────
info ""
info "=== Test 4: Load test via LB (least-conn, 200 requests) ==="
load_out=$("$ROOT/client" load "$ROOT/workload" --requests 200 --config "$ROOT/lb_client.json" 2>&1 || true)
info "Load output: $load_out"
if [[ "$load_out" != *"ERR"* && "$load_out" != *"error"* ]]; then
    pass "Load test (200 req, least-conn) completed without errors"
else
    fail "Load test (least-conn) had errors: $load_out"
fi

# ──────────────────────────────────────────────────────
# 5. Health log populated
# ──────────────────────────────────────────────────────
info ""
info "=== Test 5: Health log populated ==="
if [[ -f "$ROOT/health_lc.log" ]]; then
    lines=$(wc -l < "$ROOT/health_lc.log")
    info "health_lc.log has $lines lines"
    if [[ $lines -gt 5 ]]; then
        pass "Health log is populated ($lines lines)"
    else
        fail "Health log too small ($lines lines)"
    fi
    head -5 "$ROOT/health_lc.log"
else
    fail "health_lc.log does not exist"
fi

# ──────────────────────────────────────────────────────
# 6. Kill LB and check shutdown report
# ──────────────────────────────────────────────────────
info ""
info "=== Test 6: LB shutdown report (least-conn) ==="
kill -INT $LB_PID 2>/dev/null || true
sleep 2
if grep -q "shutdown report" "$ROOT/lb_lc.log" 2>/dev/null; then
    pass "LB shutdown report printed"
    grep -A 10 "shutdown report" "$ROOT/lb_lc.log"
else
    fail "LB shutdown report not found in lb_lc.log"
    cat "$ROOT/lb_lc.log" 2>/dev/null || true
fi

# ──────────────────────────────────────────────────────
# 7. Restart LB with least-queue algo
# ──────────────────────────────────────────────────────
info ""
info "=== Test 7: LB with least-queue algo ==="
"$ROOT/lb" --algo least-queue --health-log "$ROOT/health_lq.log" > "$ROOT/lb_lq.log" 2>&1 &
LB_PID=$!
info "LB (least-queue) started (pid $LB_PID)"
sleep 3

reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 8000 2>/dev/null || true)
if [[ "$reply" == OK* ]]; then
    pass "LB (least-queue) HEALTH probe returns: $reply"
else
    fail "LB (least-queue) HEALTH probe failed: $reply"
fi

load_out=$("$ROOT/client" load "$ROOT/workload" --requests 200 --config "$ROOT/lb_client.json" 2>&1 || true)
if [[ "$load_out" != *"ERR"* && "$load_out" != *"error"* ]]; then
    pass "Load test (200 req, least-queue) completed without errors"
else
    fail "Load test (least-queue) had errors: $load_out"
fi

kill -INT $LB_PID 2>/dev/null || true
sleep 2
if grep -q "shutdown report" "$ROOT/lb_lq.log" 2>/dev/null; then
    pass "LB (least-queue) shutdown report printed"
    grep -A 10 "shutdown report" "$ROOT/lb_lq.log"
fi

# ──────────────────────────────────────────────────────
# 8. Backend failure test (kill one backend with -9)
# ──────────────────────────────────────────────────────
info ""
info "=== Test 8: Backend failure simulation (kill -9 one backend) ==="
"$ROOT/lb" --algo least-conn --health-log "$ROOT/health_fail.log" > "$ROOT/lb_fail.log" 2>&1 &
LB_PID=$!
sleep 3

# Find and kill backend on port 9003
B3_PID=$(lsof -ti :9003 2>/dev/null | head -1 || true)
if [[ -n "$B3_PID" ]]; then
    kill -9 $B3_PID
    info "Killed backend on port 9003 (pid $B3_PID) with SIGKILL"
    sleep 3  # wait for health check to detect it

    reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 8000 2>/dev/null || true)
    if [[ "$reply" == OK* ]]; then
        pass "LB still healthy after backend 9003 killed: $reply"
    else
        fail "LB health check failed after killing backend: '$reply'"
    fi

    # Verify requests still succeed
    echo "Resilience test file" > /tmp/resilience.txt
    put_out=$("$ROOT/client" put /tmp/resilience.txt --config "$ROOT/lb_client.json" 2>&1 || true)
    if [[ "$put_out" == *"OK"* ]]; then
        pass "PUT still works with one backend killed (9003)"
    else
        fail "PUT failed after backend kill: $put_out"
    fi
    rm -f /tmp/resilience.txt

    # Check health log shows the backend as down
    sleep 2
    if grep -q "down" "$ROOT/health_fail.log" 2>/dev/null; then
        pass "Health log records backend as 'down' after kill"
    else
        fail "Health log does not record 'down' status"
    fi
else
    fail "Could not find PID for backend on port 9003"
fi

kill -INT $LB_PID 2>/dev/null || true
sleep 1

# ──────────────────────────────────────────────────────
# 9. Config flag --config override
# ──────────────────────────────────────────────────────
info ""
info "=== Test 9: LB --config flag works ==="
"$ROOT/lb" --config "$ROOT/config.json" --algo least-conn > /tmp/lb_config_test.log 2>&1 &
LB_PID=$!
sleep 3
reply=$(printf 'HEALTH\n' | nc -q1 127.0.0.1 8000 2>/dev/null || true)
if [[ "$reply" == OK* ]]; then
    pass "LB with explicit --config starts correctly"
else
    fail "LB with --config failed: '$reply'"
fi
kill -INT $LB_PID 2>/dev/null || true
sleep 1

# ──────────────────────────────────────────────────────
# 10. LB invalid --algo rejected
# ──────────────────────────────────────────────────────
info ""
info "=== Test 10: LB rejects unknown --algo ==="
algo_out=$("$ROOT/lb" --algo badvalue 2>&1 || true)
if "$ROOT/lb" --algo badvalue 2>/dev/null; then
    algo_exit=0
else
    algo_exit=$?
fi
if echo "$algo_out" | grep -q "error\|must be" && [[ "$algo_exit" -ne 0 ]]; then
    pass "LB correctly rejects unknown --algo value (exit nonzero, error message present)"
else
    fail "LB did not reject unknown --algo (status=$algo_exit, output=$algo_out)"
fi

# ──────────────────────────────────────────────────────
# Summary
# ──────────────────────────────────────────────────────
echo ""
echo "========================================"
echo "  Part B Test Summary"
echo "========================================"
echo -e "  ${GREEN}PASSED${NC}: $PASS"
echo -e "  ${RED}FAILED${NC}: $FAIL"
echo "========================================"

[[ $FAIL -eq 0 ]] && exit 0 || exit 1
