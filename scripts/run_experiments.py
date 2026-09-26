#!/usr/bin/env python3
"""Runs the six experiments A28 asks for.

For each run: starts ./server with the right policy and config, waits for
it to actually be listening, drives it with ./client load against
workload/, sends it SIGINT so it shuts down the way A26 describes
(finish admitted requests, print the summary, write the CSV), and saves
the CSV and the server's stdout log under results/.

Usage, from the repo root, after `make`:
    python3 scripts/run_experiments.py
    python3 scripts/run_experiments.py --requests 1500   # override the default 1000
    python3 scripts/run_experiments.py --only rr_t4 drr_t4   # just these runs

Each run needs the previous one's server to have actually let go of the
port first. SO_REUSEADDR (A26) means a fast restart is fine, but this
script still polls for readiness rather than trusting a fixed sleep, so
it does not depend on how fast any particular machine happens to be.
"""

import argparse
import json
import os
import signal
import socket
import subprocess
import sys
import time

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_BIN = os.path.join(REPO_ROOT, "server")
CLIENT_BIN = os.path.join(REPO_ROOT, "client")
WORKLOAD_DIR = os.path.join(REPO_ROOT, "workload")
RESULTS_DIR = os.path.join(REPO_ROOT, "results")

QUANTUM = 4096  # notes/CONTRACT.md section 7: fixed for every rr/drr run

# name, policy, needs_quantum, config file (relative to repo root)
RUNS = [
    ("fcfs_t4", "fcfs", False, "config.json"),
    ("sjf_t4", "sjf", False, "config.json"),
    ("rr_t4", "rr", True, "config.json"),
    ("drr_t4", "drr", True, "config.json"),
    ("fcfs_t1", "fcfs", False, "config_t1.json"),
    ("rr_t1", "rr", True, "config_t1.json"),
]


def read_server_addr(config_path):
    with open(config_path) as f:
        cfg = json.load(f)
    return cfg["server"]["ip"], cfg["server"]["port"]


def wait_for_port(ip, port, timeout_s=5.0):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        try:
            with socket.create_connection((ip, port), timeout=0.2):
                return True
        except OSError:
            time.sleep(0.05)
    return False


def wait_for_port_closed(ip, port, timeout_s=5.0):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        try:
            with socket.create_connection((ip, port), timeout=0.2):
                time.sleep(0.05)
                continue
        except OSError:
            return True
    return False


def run_one(name, policy, needs_quantum, config_file, requests):
    config_path = os.path.join(REPO_ROOT, config_file)
    ip, port = read_server_addr(config_path)

    store_dir = os.path.join(RESULTS_DIR, "store_" + name)
    os.makedirs(store_dir, exist_ok=True)
    csv_path = os.path.join(RESULTS_DIR, name + ".csv")
    log_path = os.path.join(RESULTS_DIR, name + ".log")

    server_cmd = [
        SERVER_BIN, "--sched", policy, "--file", store_dir,
        "--config", config_path, "--metrics-out", csv_path,
    ]
    if needs_quantum:
        server_cmd += ["--quantum", str(QUANTUM)]

    print(f"[{name}] starting server: {' '.join(os.path.basename(c) for c in server_cmd)}")
    with open(log_path, "w") as log_f:
        server = subprocess.Popen(server_cmd, stdout=log_f, stderr=subprocess.STDOUT)

        if not wait_for_port(ip, port):
            server.kill()
            print(f"[{name}] server never started listening, aborting this run", file=sys.stderr)
            return False

        client_cmd = [
            CLIENT_BIN, "load", WORKLOAD_DIR,
            "--requests", str(requests), "--config", config_path,
        ]
        print(f"[{name}] driving load: {requests} requests")
        result = subprocess.run(client_cmd, cwd=REPO_ROOT)
        if result.returncode != 0:
            print(f"[{name}] client load exited with status {result.returncode}", file=sys.stderr)

        print(f"[{name}] shutting server down (SIGINT)")
        server.send_signal(signal.SIGINT)
        try:
            server.wait(timeout=30)
        except subprocess.TimeoutExpired:
            print(f"[{name}] server did not exit within 30s, sending SIGTERM", file=sys.stderr)
            server.terminate()
            server.wait(timeout=10)

    wait_for_port_closed(ip, port)  # let the port fully clear before the next run starts

    row_count = 0
    if os.path.exists(csv_path):
        with open(csv_path) as f:
            row_count = max(0, sum(1 for _ in f) - 1)  # minus the header
    print(f"[{name}] done, {row_count} rows in {os.path.basename(csv_path)}\n")
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--requests", type=int, default=1000,
                     help="timed requests per run (A28 requires at least 1000)")
    ap.add_argument("--only", nargs="*", default=None,
                     help="run only these run names, e.g. --only rr_t4 drr_t4")
    args = ap.parse_args()

    if args.requests < 1000:
        print("warning: A28 requires at least 1000 requests per run", file=sys.stderr)

    if not os.path.exists(SERVER_BIN) or not os.path.exists(CLIENT_BIN):
        print("error: server and client must be built first (run `make`)", file=sys.stderr)
        sys.exit(1)
    if not os.path.isdir(WORKLOAD_DIR) or not os.listdir(WORKLOAD_DIR):
        print("error: workload/ is empty, run scripts/make_workload.py first", file=sys.stderr)
        sys.exit(1)

    os.makedirs(RESULTS_DIR, exist_ok=True)

    runs = RUNS
    if args.only:
        runs = [r for r in RUNS if r[0] in args.only]
        missing = set(args.only) - {r[0] for r in RUNS}
        if missing:
            print(f"error: unknown run name(s): {sorted(missing)}", file=sys.stderr)
            sys.exit(1)

    ok = True
    for name, policy, needs_quantum, config_file in runs:
        ok = run_one(name, policy, needs_quantum, config_file, args.requests) and ok

    if not ok:
        print("one or more runs had a problem, check the messages above", file=sys.stderr)
        sys.exit(1)
    print("all requested runs finished")


if __name__ == "__main__":
    main()
