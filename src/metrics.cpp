#include "metrics.h"

#include <algorithm>
#include <cstdio>
#include <limits>

void Metrics::record(const MetricsRow& row) {
    std::lock_guard<std::mutex> lock(mu_);
    rows_.push_back(row);
}

void Metrics::note_a14() {
    a14_count_.fetch_add(1, std::memory_order_relaxed);
}

void Metrics::write_csv(const std::string& path) const {
    std::lock_guard<std::mutex> lock(mu_);
    FILE* f = fopen(path.c_str(), "w");
    if (!f) {
        fprintf(stderr, "error: cannot open metrics file '%s' for writing\n", path.c_str());
        return;
    }
    fprintf(f, "request_id,op,filename,bytes,rounds,forfeited_bytes,arrival_ns,start_ns,finish_ns\n");
    for (const auto& r : rows_) {
        fprintf(f, "%lld,%s,%s,%lld,%d,%lld,%lld,%lld,%lld\n", r.id, r.op.c_str(),
                r.name.c_str(), r.bytes, r.rounds, r.forfeited_bytes, r.arrival_ns,
                r.start_ns, r.finish_ns);
    }
    fclose(f);
}

void Metrics::print_summary() const {
    std::lock_guard<std::mutex> lock(mu_);
    long long n = static_cast<long long>(rows_.size());
    printf("--- shutdown summary ---\n");
    printf("requests_completed: %lld\n", n);
    if (n > 0) {
        long long min_arrival = std::numeric_limits<long long>::max();
        long long max_finish = std::numeric_limits<long long>::min();
        for (const auto& r : rows_) {
            min_arrival = std::min(min_arrival, r.arrival_ns);
            max_finish = std::max(max_finish, r.finish_ns);
        }
        double window_s = static_cast<double>(max_finish - min_arrival) / 1e9;
        if (window_s > 0) {
            printf("throughput_req_per_s: %.3f\n", static_cast<double>(n) / window_s);
        }
    }
    printf("a14_fired: %lld\n", a14_count_.load());
    printf("------------------------\n");
}
