#!/usr/bin/env python3
"""Builds the workload files used for the Part A experiments.

Reads its sizing rules from notes/CONTRACT.md section 7: three plain files
(small, medium, large) with ordinary 60 to 80 byte lines, and two more of
the same medium and large sizes that also contain long lines (6 to 10 KB),
spaced every 20 to 40 short lines, so rr has something to forfeit against
and preempt more than once or twice (A27).

Run from the repo root:
    python3 scripts/make_workload.py
"""

import os
import random

OUT_DIR = "workload"
SEED = 20260924  # fixed, so the files are the same every time we regenerate them

WORDS = ("alpha beta gamma delta epsilon zeta eta theta iota kappa "
         "lambda mu nu xi omicron pi rho sigma tau upsilon phi chi psi omega").split()


def short_line(rng, target_len):
    """One line of roughly target_len bytes, built out of whole words so
    it reads like ordinary text rather than random bytes."""
    parts = []
    total = 0
    while total < target_len - 8:
        w = rng.choice(WORDS)
        parts.append(w)
        total += len(w) + 1
    line = " ".join(parts)
    # pad or trim to land inside the 60 to 80 byte window including the newline
    while len(line) + 1 < 60:
        line += " " + rng.choice(WORDS)
    line = line[:79]
    return line + "\n"


def long_line(rng, target_len):
    """One line of roughly target_len bytes (6 to 10 KB), same idea, just
    a lot more words strung together."""
    parts = []
    total = 0
    while total < target_len:
        w = rng.choice(WORDS)
        parts.append(w)
        total += len(w) + 1
    return " ".join(parts) + "\n"


def build_short_only(rng, approx_size):
    lines = []
    total = 0
    while total < approx_size:
        line = short_line(rng, rng.randint(60, 80))
        lines.append(line)
        total += len(line)
    return "".join(lines)


def build_with_long_lines(rng, approx_size):
    lines = []
    total = 0
    since_long = 0
    next_long_at = rng.randint(20, 40)
    while total < approx_size:
        if since_long >= next_long_at:
            line = long_line(rng, rng.randint(6000, 10000))
            since_long = 0
            next_long_at = rng.randint(20, 40)
        else:
            line = short_line(rng, rng.randint(60, 80))
            since_long += 1
        lines.append(line)
        total += len(line)
    return "".join(lines)


def write_file(rng, name, builder, approx_size):
    content = builder(rng, approx_size)
    path = os.path.join(OUT_DIR, name)
    with open(path, "w") as f:
        f.write(content)
    print(f"{name}: {len(content)} bytes, {content.count(chr(10))} lines")


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    rng = random.Random(SEED)

    write_file(rng, "small_short.txt", build_short_only, 1024)
    write_file(rng, "medium_short.txt", build_short_only, 30 * 1024)
    write_file(rng, "large_short.txt", build_short_only, 150 * 1024)
    write_file(rng, "medium_long.txt", build_with_long_lines, 30 * 1024)
    write_file(rng, "large_long.txt", build_with_long_lines, 150 * 1024)


if __name__ == "__main__":
    main()
