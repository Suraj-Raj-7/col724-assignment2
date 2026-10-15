#!/usr/bin/env bash
# stop_backends.sh
# kills all four backend server instances started by start_backends.sh

pkill -f "server.*--config.*backend[1-4].json" 2>/dev/null || true
echo "backends stopped"
