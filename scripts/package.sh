#!/usr/bin/env bash
# Build the Part A submission zip.
# Run from the repo root: bash scripts/package.sh
# Produces: "2026MCS2801 2026MCS2257 A.zip" in the repo root.

set -e

ZIP_NAME="2026MCS2801 2026MCS2257 A.zip"

# Sanity checks.
if [ ! -f Makefile ]; then
    echo "error: run this from the repo root" >&2
    exit 1
fi

for f in README.md; do
    if [ ! -f "$f" ]; then
        echo "error: $f not found, cannot package without it" >&2
        exit 1
    fi
done

if ls plots/*.png plots/*.pdf 2>/dev/null | grep -q .; then
    :
else
    echo "error: no plots found in plots/, run scripts/analyze.py first" >&2
    exit 1
fi

if ls report/*.pdf 2>/dev/null | grep -q .; then
    :
else
    echo "warning: no report PDF found in report/ -- report.tex will be included instead." >&2
    echo "         Compile with: pdflatex report/report.tex" >&2
fi

# Remove any old zip.
rm -f "$ZIP_NAME"

# Build the include list.
# Source code.
INCLUDE=(
    src/client.cpp
    src/config.cpp
    src/config.h
    src/metrics.cpp
    src/metrics.h
    src/net.cpp
    src/net.h
    src/request.h
    src/sched_queue.cpp
    src/sched_queue.h
    src/server.cpp
    Makefile
    config.json
    config_t1.json
    README.md
)

# Scripts.
for f in scripts/make_workload.py scripts/run_experiments.py scripts/analyze.py; do
    INCLUDE+=("$f")
done

# Workload files.
for f in workload/*.txt; do
    INCLUDE+=("$f")
done

# Results CSVs and logs.
for f in results/*.csv results/*.log; do
    INCLUDE+=("$f")
done

# Plots.
for f in plots/*.png plots/*.pdf; do
    [ -f "$f" ] && INCLUDE+=("$f")
done

# Report: PDF if it exists, always include the .tex source.
if ls report/*.pdf 2>/dev/null | grep -q .; then
    for f in report/*.pdf; do
        [ -f "$f" ] && INCLUDE+=("$f")
    done
fi
for f in report/*.tex; do
    [ -f "$f" ] && INCLUDE+=("$f")
done

# Also include the third-party JSON header.
if [ -f third_party/nlohmann/json.hpp ]; then
    INCLUDE+=(third_party/nlohmann/json.hpp)
fi

echo "Packaging ${#INCLUDE[@]} items ..."
zip "$ZIP_NAME" "${INCLUDE[@]}"
echo "Created: $ZIP_NAME"
echo ""
echo "Contents:"
unzip -l "$ZIP_NAME"
