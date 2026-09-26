#ifndef REQUEST_H
#define REQUEST_H

#include <cstdio>
#include <string>
#include <vector>

enum class Op { GET, PUT };

// One admitted-but-unserved request. A worker thread pops one of these,
// serves it for a while, and either finishes it or (under rr/drr) puts
// it back at the tail of the queue. Everything a round needs to resume
// correctly next time lives here, per A17 (preemption must not lose state).
struct Request {
    long long id = 0;
    long long seq = 0;    // admission order, used by sjf to break ties on equal size
    Op op = Op::GET;
    std::string name;     // wire name, already checked by validate_name()
    long long bytes = 0;  // declared size: file size for GET, header count for PUT
    int fd = -1;           // the client socket for this one connection

    // GET: file we read from disk. PUT: file we write to (a temp file,
    // renamed into place on completion). Kept open across rounds so the
    // read/write position carries over without us tracking it by hand.
    FILE* file = nullptr;
    std::string tmp_path;  // only used for PUT

    long long offset = 0;  // bytes moved so far (used for PUT round math)
    long long deficit = 0; // drr only, A15

    std::string final_path; // PUT only: where tmp_path gets renamed to on completion

    int rounds = 0;
    long long forfeited_bytes = 0;

    long long arrival_ns = 0;
    long long start_ns = 0;
    bool started = false;

    // For PUT: bytes already pulled off the socket during header parsing
    // (the header read can overshoot into the body, see the protocol
    // note about one recv() returning header and body together) but not
    // yet written to disk.
    std::vector<char> leftover;
};

#endif
