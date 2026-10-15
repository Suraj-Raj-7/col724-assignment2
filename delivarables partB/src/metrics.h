#ifndef METRICS_H
#define METRICS_H

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "request.h"

// One finished request's worth of numbers, copied out of the Request
// object at the moment it completes so the CSV writer does not need to
// touch the live Request (which by then has been freed).
struct MetricsRow {
    long long id;
    std::string op;
    std::string name;
    long long bytes;
    int rounds;
    long long forfeited_bytes;
    long long arrival_ns;
    long long start_ns;
    long long finish_ns;
};

// Collects rows as requests complete, then writes the CSV and prints
// the shutdown summary (A23, A26). One instance per server run.
class Metrics {
public:
    void record(const MetricsRow& row);
    void note_a14();  // A14 fired once, tracked outside the CSV (A5 note)

    void write_csv(const std::string& path) const;
    void print_summary() const;

private:
    mutable std::mutex mu_;
    std::vector<MetricsRow> rows_;
    std::atomic<long long> a14_count_{0};
};

#endif
