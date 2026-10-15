#!/usr/bin/env bash
# Build the Part B submission zip.
# Run from the repo root: bash scripts/package_partb.sh
# Produces: "2026MCS2801 2026MCS2257 B.zip" in the repo root.

set -euo pipefail

ZIP_NAME="2026MCS2801 2026MCS2257 B.zip"

# Sanity checks.
if [ ! -f Makefile ]; then
    echo "error: run this from the repo root" >&2
    exit 1
fi

if [ ! -f README.md ]; then
    echo "error: README.md not found, cannot package without it" >&2
    exit 1
fi

# Ensure Part B plots exist (generate them if missing)
if [ ! -f plots/b13_request_distribution.png ] || [ ! -f plots/b14_fault_injection.png ]; then
    echo "Generating Part B plots via scripts/plot_partb.py..."
    python3 scripts/plot_partb.py
fi

# Check for report PDF
REPORT_FOUND=false
if ls report/*.pdf 2>/dev/null | grep -q .; then
    REPORT_FOUND=true
    echo "Found report PDF in report/"
else
    echo "NOTE: No report PDF found in report/."
    echo "      You can place your report PDF in report/ and rerun this script,"
    echo "      or add it directly with: zip -u \"$ZIP_NAME\" <path_to_report.pdf>"
fi

# Remove old zip if present
rm -f "$ZIP_NAME"

# Build the include list
INCLUDE=(
    src/lb.cpp
    src/config.cpp
    src/config.h
    src/net.cpp
    src/net.h
    src/server.cpp
    src/client.cpp
    src/metrics.cpp
    src/metrics.h
    src/request.h
    src/sched_queue.cpp
    src/sched_queue.h
    Makefile
    config.json
    lb_client.json
    README.md
    partb_test_results.md
    scripts/start_backends.sh
    scripts/stop_backends.sh
    scripts/backend1.json
    scripts/backend2.json
    scripts/backend3.json
    scripts/backend4.json
    scripts/plot_partb.py
    scripts/make_workload.py
    scripts/package_partb.sh
    run_b13.sh
    run_b14.sh
    test_partb.sh
)

# Third-party JSON header
if [ -f third_party/nlohmann/json.hpp ]; then
    INCLUDE+=(third_party/nlohmann/json.hpp)
fi

# Workload files
for f in workload/*.txt; do
    [ -f "$f" ] && INCLUDE+=("$f")
done

# Part B plots
for f in plots/b13_*.png plots/b14_*.png plots/health_*.png; do
    [ -f "$f" ] && INCLUDE+=("$f")
done

# Health check logs and experiment outputs
for f in b13_results/* b14_results/*; do
    [ -f "$f" ] && INCLUDE+=("$f")
done
for f in health*.log; do
    [ -f "$f" ] && INCLUDE+=("$f")
done

# Include report PDF if it exists
if [ "$REPORT_FOUND" = true ]; then
    for f in report/*.pdf; do
        [ -f "$f" ] && INCLUDE+=("$f")
    done
fi
for f in report/*.tex; do
    [ -f "$f" ] && INCLUDE+=("$f")
done

echo "Packaging ${#INCLUDE[@]} items into '$ZIP_NAME'..."
zip -q "$ZIP_NAME" "${INCLUDE[@]}"
echo "Created: $ZIP_NAME"
echo ""
echo "=== ZIP Contents ==="
unzip -l "$ZIP_NAME"
