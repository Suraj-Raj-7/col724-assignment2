#!/usr/bin/env bash
# start_backends.sh
# fires up four Part A server instances on ports 9001-9004, one per config file.
# usage: ./scripts/start_backends.sh [--sched fcfs|sjf|rr|drr] [--quantum Q]
#
# backend 1 is intentionally configured as the slow one (server_threads=1)
# in its config file — change backend1.json if you want a different setup.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$SCRIPT_DIR/.."

SCHED="rr"
QUANTUM=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --sched)   SCHED="$2";   shift 2 ;;
        --quantum) QUANTUM="$2"; shift 2 ;;
        *) echo "unknown flag $1"; exit 1 ;;
    esac
done

EXTRA_FLAGS=""
if [[ -n "$QUANTUM" ]]; then
    EXTRA_FLAGS="--quantum $QUANTUM"
fi

FILE_DIR="$ROOT/workload"
mkdir -p "$FILE_DIR"

echo "starting backends with --sched $SCHED $EXTRA_FLAGS"

for i in 1 2 3 4; do
    cfg="$ROOT/scripts/backend${i}.json"
    logfile="$ROOT/backend${i}.log"
    setsid "$ROOT/server" --sched "$SCHED" $EXTRA_FLAGS --file "$FILE_DIR" --config "$cfg" \
        --metrics-out "$ROOT/backend${i}_metrics.csv" > "$logfile" 2>&1 &
    disown $!
    echo "  started backend $i (pid $!) on port 900$i, log: backend${i}.log"
done

echo "all four backends started. run stop_backends.sh to kill them."
