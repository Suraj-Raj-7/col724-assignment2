#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "metrics.h"
#include "net.h"
#include "request.h"
#include "sched_queue.h"

namespace {

// ---- small helpers ---------------------------------------------------

long long now_ns() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<long long>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

// A25: reject a name containing '/' or equal to '.' or '..'. Anything
// else is a plain file name inside --file, nothing that could walk out
// of that directory.
bool valid_name(const std::string& name) {
    if (name.empty()) return false;
    if (name == "." || name == "..") return false;
    if (name.find('/') != std::string::npos) return false;
    return true;
}

std::atomic<bool> g_shutdown{false};

void on_signal(int) {
    g_shutdown.store(true);
}

// ---- command line and setup -------------------------------------------

struct Args {
    Policy sched = Policy::FCFS;
    bool sched_given = false;
    long long quantum = 0;
    bool quantum_given = false;
    std::string file_dir;
    bool file_given = false;
    int p = 1;
    std::string config_path = "config.json";
    std::string metrics_out = "metrics.csv";
};

void usage_error(const std::string& msg) {
    fprintf(stderr, "error: %s\n", msg.c_str());
    std::exit(1);
}

Args parse_args(int argc, char** argv) {
    Args a;
    std::string sched_str;
    for (int i = 1; i < argc; i++) {
        std::string flag = argv[i];
        auto next = [&](const char* name) -> std::string {
            if (i + 1 >= argc) usage_error(std::string("missing value for ") + name);
            return argv[++i];
        };
        if (flag == "--sched") {
            sched_str = next("--sched");
            a.sched_given = true;
        } else if (flag == "--quantum") {
            std::string v = next("--quantum");
            char* end = nullptr;
            long long q = std::strtoll(v.c_str(), &end, 10);
            if (end == v.c_str() || *end != '\0' || q <= 0) {
                usage_error("--quantum must be a positive integer");
            }
            a.quantum = q;
            a.quantum_given = true;
        } else if (flag == "--file") {
            a.file_dir = next("--file");
            a.file_given = true;
        } else if (flag == "--p") {
            std::string v = next("--p");
            char* end = nullptr;
            long p = std::strtol(v.c_str(), &end, 10);
            if (end == v.c_str() || *end != '\0' || p <= 0) {
                usage_error("--p must be a positive integer");
            }
            a.p = static_cast<int>(p);
        } else if (flag == "--config") {
            a.config_path = next("--config");
        } else if (flag == "--metrics-out") {
            a.metrics_out = next("--metrics-out");
        } else {
            usage_error("unknown flag '" + flag + "'");
        }
    }

    if (!a.sched_given) usage_error("missing required flag --sched");
    try {
        a.sched = parse_policy(sched_str);
    } catch (const std::exception& e) {
        usage_error(e.what());
    }
    if (!a.file_given) usage_error("missing required flag --file");

    bool needs_quantum = (a.sched == Policy::RR || a.sched == Policy::DRR);
    if (needs_quantum && !a.quantum_given) {
        usage_error("--quantum is required when --sched is rr or drr");
    }
    if (!needs_quantum && a.quantum_given) {
        usage_error("--quantum is not accepted when --sched is fcfs or sjf");
    }

    struct stat st{};
    if (stat(a.file_dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        usage_error("--file directory '" + a.file_dir + "' does not exist");
    }

    return a;
}

// ---- reading one line out of an open file, for the GET line rules -----

// Reads one line (up to and including '\n', or up to EOF for a final
// line with no '\n', A6) starting at the file's current position.
// Leaves the file positioned right after the line. Returns false at
// EOF with nothing left to read.
bool read_file_line(FILE* f, std::string& line) {
    line.clear();
    int c;
    while ((c = fgetc(f)) != EOF) {
        line.push_back(static_cast<char>(c));
        if (c == '\n') return true;
    }
    return !line.empty();
}

// ---- the running server, bundled so worker functions can share it -----

struct Server {
    Args args;
    SchedQueue queue;
    Metrics metrics;
    std::atomic<long long> next_id{1};

    explicit Server(Args a) : args(std::move(a)), queue(args.sched) {}

    std::string path_for(const std::string& name) const {
        return args.file_dir + "/" + name;
    }
};

// Flushes a batch of --p lines with one send_all call. Returns false if
// the connection broke.
bool flush_batch(int fd, std::string& batch) {
    if (batch.empty()) return true;
    bool ok = send_all(fd, batch.data(), batch.size());
    batch.clear();
    return ok;
}

// Serves one round of a GET. allowance is effectively unlimited for
// fcfs/sjf, which makes the whole file go out in a single "round".
// Returns true if the request is now fully sent.
//
// The three preemption-ending cases (A13's normal forfeiture, A14's rr
// overrun, and drr's deficit banking) are handled where the next line
// does not fit what is left of the round; see notes/STUDY_NOTES.md for
// why A14 only fires when the oversized line is the very first one of
// its round.
bool serve_get_round(Server& srv, Request* req, bool bounded, bool is_drr) {
    long long allowance =
        bounded ? (is_drr ? req->deficit + srv.args.quantum : srv.args.quantum)
                : std::numeric_limits<long long>::max();
    long long used = 0;
    std::string batch;
    int batched_lines = 0;

    while (true) {
        long saved_pos = ftell(req->file);
        std::string line;
        bool got = read_file_line(req->file, line);
        if (!got) {
            // End of file: nothing left to send, the transfer is done.
            flush_batch(req->fd, batch);
            return true;
        }
        long long L = static_cast<long long>(line.size());

        if (L <= allowance - used) {
            batch += line;
            batched_lines++;
            used += L;
            if (batched_lines >= srv.args.p) {
                if (!flush_batch(req->fd, batch)) return true;  // broken pipe, let cleanup close it
                batched_lines = 0;
            }
            continue;
        }

        // This line does not fit in what is left of the round.
        fseek(req->file, saved_pos, SEEK_SET);  // put it back, unconsumed

        if (used == 0 && bounded && !is_drr && L > srv.args.quantum) {
            // A14: the line is bigger than a whole fresh quantum, so rr
            // sends it anyway and overruns, rather than requeueing a
            // request that would never make progress otherwise.
            flush_batch(req->fd, batch);
            fseek(req->file, saved_pos + L, SEEK_SET);
            send_all(req->fd, line.data(), line.size());
            srv.metrics.note_a14();
            // that line may have been the last one in the file
            long check_pos = ftell(req->file);
            std::string peek;
            bool more = read_file_line(req->file, peek);
            if (!more) return true;
            fseek(req->file, check_pos, SEEK_SET);
            return false;
        }

        if (used == 0 && is_drr) {
            // drr has no A14 escape hatch (A16): the whole allowance is
            // unused this round, so it is simply banked into the
            // deficit and tried again once the deficit has grown enough.
            flush_batch(req->fd, batch);
            req->deficit = allowance;
            return false;
        }

        // Ordinary preemption: some lines already went out this round
        // (fcfs/sjf never reach this branch, their allowance never runs out).
        flush_batch(req->fd, batch);
        if (is_drr) {
            req->deficit = allowance - used;
        } else if (bounded) {
            req->forfeited_bytes += (allowance - used);
        }
        return false;
    }
}

// Serves one round of a PUT. Opaque bytes, no line logic (A9). Returns
// true once the declared byte count has all been written to disk.
bool serve_put_round(Request* req, long long quantum, bool bounded) {
    long long remaining_total = req->bytes - req->offset;
    long long take = bounded ? std::min<long long>(quantum, remaining_total) : remaining_total;

    std::vector<char> buf(static_cast<size_t>(take));
    if (take > 0) {
        if (!recv_exact(req->fd, buf.data(), static_cast<size_t>(take), req->leftover)) {
            // Connection broke mid-body. Nothing more we can do for
            // this request, treat it as finished so the worker cleans
            // up instead of looping forever.
            return true;
        }
        fwrite(buf.data(), 1, buf.size(), req->file);
    }
    req->offset += take;

    if (req->offset >= req->bytes) {
        fflush(req->file);
        fclose(req->file);
        req->file = nullptr;
        rename(req->tmp_path.c_str(), req->final_path.c_str());
        send_ok(req->fd, 0);
        return true;
    }
    return false;
}

void finish_request(Server& srv, Request* req) {
    long long finish = now_ns();
    close(req->fd);

    MetricsRow row;
    row.id = req->id;
    row.op = (req->op == Op::GET) ? "GET" : "PUT";
    row.name = req->name;
    row.bytes = req->bytes;
    row.rounds = req->rounds;
    row.forfeited_bytes = req->forfeited_bytes;
    row.arrival_ns = req->arrival_ns;
    row.start_ns = req->start_ns;
    row.finish_ns = finish;
    srv.metrics.record(row);

    if (req->file) fclose(req->file);
    delete req;
}

void worker_loop(Server* srv) {
    bool bounded = (srv->args.sched == Policy::RR || srv->args.sched == Policy::DRR);
    bool is_drr = (srv->args.sched == Policy::DRR);

    while (true) {
        Request* req = srv->queue.pop();
        if (req == nullptr) return;  // shutting down, queue drained

        if (!req->started) {
            req->start_ns = now_ns();
            req->started = true;
        }
        req->rounds++;

        bool done;
        if (req->op == Op::GET) {
            done = serve_get_round(*srv, req, bounded, is_drr);
        } else {
            long long q = bounded ? srv->args.quantum : 0;
            done = serve_put_round(req, q, bounded);
        }

        if (done) {
            finish_request(*srv, req);
        } else {
            srv->queue.push(req);
        }
    }
}

// ---- one client connection: parse the header, admit or answer --------

void handle_get(Server& srv, int fd, const std::string& name) {
    if (!valid_name(name)) {
        send_err(fd, "invalid file name");
        close(fd);
        return;
    }
    std::string path = srv.path_for(name);
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        send_err(fd, "no such file");
        close(fd);
        return;
    }
    fseek(f, 0, SEEK_END);
    long long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (!send_ok(fd, size)) {
        fclose(f);
        close(fd);
        return;
    }

    Request* req = new Request();
    req->id = srv.next_id.fetch_add(1);
    req->op = Op::GET;
    req->name = name;
    req->bytes = size;
    req->fd = fd;
    req->file = f;
    req->arrival_ns = now_ns();
    srv.queue.push(req);
}

void handle_put(Server& srv, int fd, const std::string& name, long long bytes,
                 std::vector<char>& leftover) {
    if (!valid_name(name)) {
        send_err(fd, "invalid file name");
        close(fd);
        return;
    }
    if (bytes < 0) {
        send_err(fd, "negative byte count");
        close(fd);
        return;
    }

    long long id = srv.next_id.fetch_add(1);
    // The temp file name includes the request id, not just the target
    // name, so two clients PUTting the same filename at the same time
    // each get their own private temp file instead of both truncating
    // and writing into one shared file descriptor pair. Whichever
    // finishes and renames last simply becomes the final content, the
    // same "last writer wins" outcome a real filesystem would give you
    // for concurrent writes to one name, rather than interleaved,
    // corrupted bytes from two unrelated transfers.
    std::string final_path = srv.path_for(name);
    std::string tmp_path = final_path + "." + std::to_string(id) + ".tmp";

    FILE* f = fopen(tmp_path.c_str(), "wb");
    if (!f) {
        send_err(fd, "cannot open target for writing");
        close(fd);
        return;
    }

    if (!send_ok(fd, 0)) {
        fclose(f);
        close(fd);
        return;
    }

    Request* req = new Request();
    req->id = id;
    req->op = Op::PUT;
    req->name = name;
    req->bytes = bytes;
    req->fd = fd;
    req->file = f;
    req->tmp_path = tmp_path;
    req->final_path = final_path;
    req->leftover = std::move(leftover);
    req->arrival_ns = now_ns();
    srv.queue.push(req);
}

void handle_connection(Server* srv, int fd) {
    std::string line;
    std::vector<char> leftover;
    if (!read_header_line(fd, line, leftover, 2)) {
        close(fd);  // no valid header within the timeout, nothing to answer
        return;
    }
    if (!line.empty() && line.back() == '\n') line.pop_back();

    size_t sp1 = line.find(' ');
    std::string verb = (sp1 == std::string::npos) ? line : line.substr(0, sp1);

    if (verb == "HEALTH") {
        send_ok(fd, srv->queue.depth());
        close(fd);
        return;
    }
    if (verb == "GET") {
        if (sp1 == std::string::npos) {
            send_err(fd, "malformed GET request");
            close(fd);
            return;
        }
        std::string name = line.substr(sp1 + 1);
        handle_get(*srv, fd, name);
        return;
    }
    if (verb == "PUT") {
        if (sp1 == std::string::npos) {
            send_err(fd, "malformed PUT request");
            close(fd);
            return;
        }
        std::string rest = line.substr(sp1 + 1);
        size_t sp2 = rest.find(' ');
        if (sp2 == std::string::npos) {
            send_err(fd, "malformed PUT request");
            close(fd);
            return;
        }
        std::string name = rest.substr(0, sp2);
        std::string count_str = rest.substr(sp2 + 1);
        char* end = nullptr;
        long long bytes = std::strtoll(count_str.c_str(), &end, 10);
        if (end == count_str.c_str() || *end != '\0') {
            send_err(fd, "byte count is not numeric");
            close(fd);
            return;
        }
        handle_put(*srv, fd, name, bytes, leftover);
        return;
    }

    send_err(fd, "unknown request");
    close(fd);
}

}  // namespace

int main(int argc, char** argv) {
    Args args = parse_args(argc, argv);
    Config cfg = load_config_or_exit(args.config_path, false);

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    Server srv(args);

    std::vector<std::thread> workers;
    for (int i = 0; i < cfg.server.server_threads; i++) {
        workers.emplace_back(worker_loop, &srv);
    }

    int listen_fd = make_listen_socket(cfg.server.ip, cfg.server.port);
    // Accept with a short timeout so the accept loop can notice
    // g_shutdown without needing a signalfd or self-pipe.
    timeval tv{};
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(listen_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::vector<std::thread> conn_threads;
    while (!g_shutdown.load()) {
        int fd = accept(listen_fd, nullptr, nullptr);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            break;
        }
        conn_threads.emplace_back(handle_connection, &srv, fd);
    }
    close(listen_fd);

    for (auto& t : conn_threads) t.join();  // let admitted connections finish parsing (A26)
    srv.queue.shutdown();
    for (auto& t : workers) t.join();

    srv.metrics.print_summary();
    srv.metrics.write_csv(args.metrics_out);
    return 0;
}
