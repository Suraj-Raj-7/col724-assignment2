#!/bin/bash
./scripts/start_backends.sh --sched rr --quantum 4096
./lb --config config.json --algo least-conn &
wait
