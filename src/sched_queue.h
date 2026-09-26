#ifndef SCHED_QUEUE_H
#define SCHED_QUEUE_H

#include <condition_variable>
#include <deque>
#include <mutex>

#include "request.h"

enum class Policy { FCFS, SJF, RR, DRR };

Policy parse_policy(const std::string& s);  // throws std::runtime_error on unknown name

// The queue of admitted-but-unserved requests (A5). One instance is
// shared by every worker thread and by the parser threads that admit
// new requests.
//
// fcfs, rr and drr all use plain arrival order for the queue itself.
// Under rr/drr a request that gets preempted is pushed back at the
// tail, same as a brand new arrival, so a deque covers all three: the
// policies differ only in what a worker does with a request once it
// has it, not in how the queue is ordered.
//
// sjf needs the smallest declared size first, with ties going to
// whichever request arrived first, so it keeps a separate sorted
// container instead.
class SchedQueue {
public:
    explicit SchedQueue(Policy p) : policy_(p) {}

    // Adds a request. Used both for brand new arrivals and for
    // preempted requests going back to the tail.
    void push(Request* req);

    // Blocks until a request is available or shutdown() was called.
    // Returns nullptr only when shutting down and the queue is empty,
    // which is the worker threads' signal to exit.
    Request* pop();

    // Wakes every worker and makes pop() return nullptr once the queue
    // drains, so threads can be joined during shutdown (A26).
    void shutdown();

    // Current queue depth, used for the HEALTH reply (B8). Includes
    // requests that were preempted and requeued, same as a fresh one.
    long depth();

private:
    Policy policy_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Request*> fifo_;      // fcfs, rr, drr
    std::deque<Request*> sjf_queue_; // sjf, kept sorted on insert
    bool shutting_down_ = false;
    long long sjf_seq_ = 0;          // arrival order tie-break for sjf
};

#endif
