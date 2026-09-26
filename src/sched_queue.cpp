#include "sched_queue.h"

#include <algorithm>
#include <stdexcept>

Policy parse_policy(const std::string& s) {
    if (s == "fcfs") return Policy::FCFS;
    if (s == "sjf") return Policy::SJF;
    if (s == "rr") return Policy::RR;
    if (s == "drr") return Policy::DRR;
    throw std::runtime_error("unknown --sched value '" + s + "'");
}

void SchedQueue::push(Request* req) {
    std::lock_guard<std::mutex> lock(mu_);
    if (policy_ == Policy::SJF) {
        // sjf_queue_ stays sorted by (bytes, seq) at all times, so pop()
        // just takes the front. Requests only ever arrive here once,
        // sjf has no preemption, so there is no requeue case to handle.
        if (req->seq == 0) req->seq = ++sjf_seq_;
        auto it = std::upper_bound(
            sjf_queue_.begin(), sjf_queue_.end(), req,
            [](const Request* a, const Request* b) {
                if (a->bytes != b->bytes) return a->bytes < b->bytes;
                return a->seq < b->seq;
            });
        sjf_queue_.insert(it, req);
    } else {
        fifo_.push_back(req);
    }
    cv_.notify_one();
}

Request* SchedQueue::pop() {
    std::unique_lock<std::mutex> lock(mu_);
    auto& q = (policy_ == Policy::SJF) ? sjf_queue_ : fifo_;
    cv_.wait(lock, [&] { return !q.empty() || shutting_down_; });
    if (q.empty()) return nullptr;  // shutting down, nothing left
    Request* req = q.front();
    q.pop_front();
    return req;
}

void SchedQueue::shutdown() {
    std::lock_guard<std::mutex> lock(mu_);
    shutting_down_ = true;
    cv_.notify_all();
}

long SchedQueue::depth() {
    std::lock_guard<std::mutex> lock(mu_);
    return static_cast<long>(fifo_.size() + sjf_queue_.size());
}
