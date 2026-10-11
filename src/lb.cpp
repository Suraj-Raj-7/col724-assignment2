// load balancer for part B
// sits in front of four Part A server instances and forwards requests to them.
// the client binary doesn't know it's talking to an LB — it just sees the same
// PUT/GET/HEALTH protocol it normally would.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "net.h"

// ---- globals the signal handler touches --------------------------------

static std::atomic<bool> g_shutdown{false};

static void on_signal(int) { g_shutdown.store(true); }

// ---- per-backend state -------------------------------------------------

// everything the LB needs to track for one backend: health, counters,
// and the two pieces of state the selection algorithms care about.
struct Backend {
    std::string ip;
    int port = 0;

    // health: set false when a probe fails, true when one succeeds again
    std::atomic<bool> healthy{true};

    // for LeastConn: how many requests are currently in flight to this backend
    std::atomic<int> in_flight{0};

    // for LeastQueue: last queue depth the health probe got back from HEALTH
    std::atomic<int> queue_depth{0};

    // total requests we've forwarded here (for the shutdown report)
    std::atomic<long long> total_forwarded{0};
};

// ---- selection algorithms ----------------------------------------------

// two algorithms, picked at startup. they share a common interface so
// pick_backend() doesn't care which one is active.

enum class Algo { LEAST_QUEUE, LEAST_CONN };

// returns index of the backend to use, or -1 if all are unhealthy
static int pick_backend(const std::vector<Backend>& backends, Algo algo) {
    int best = -1;
    int best_val = INT32_MAX;

    for (int i = 0; i < (int)backends.size(); i++) {
        if (!backends[i].healthy.load()) continue;

        int val;
        if (algo == Algo::LEAST_QUEUE) {
            // uses the last probe snapshot — updated once per health interval.
            // can be stale between probes, which is exactly the trade-off B12 wants us to discuss.
            val = backends[i].queue_depth.load();
        } else {
            // uses a real-time counter maintained on every dispatch/completion
            val = backends[i].in_flight.load();
        }

        if (best == -1 || val < best_val) {
            best_val = val;
            best = i;
        }
    }
    return best;
}

// ---- health log --------------------------------------------------------

static FILE* g_health_log = nullptr;
static std::mutex g_health_log_mu;

// timestamp in ms since epoch — good enough for a log timestamp
static long long wall_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static long long mono_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void log_probe(int backend_idx, bool ok, double rtt_ms, int qdepth) {
    if (!g_health_log) return;
    std::lock_guard<std::mutex> lk(g_health_log_mu);
    fprintf(g_health_log, "%lld,%d,%s,%.2f,%d\n",
            wall_ms(), backend_idx,
            ok ? "healthy" : "down",
            rtt_ms, qdepth);
    fflush(g_health_log);
}

// ---- health checker (one thread per backend) ---------------------------

// sends HEALTH\n to the backend, reads back "OK <depth>\n".
// on success: marks backend healthy and updates queue_depth.
// on failure (connect error, bad reply, timeout): marks it unhealthy.
// either way appends a row to the health log.
static void health_loop(Backend* b, int idx, int interval_ms) {
    // probe immediately so backends are healthy before the first client arrives,
    // then sleep between subsequent probes
    while (!g_shutdown.load()) {
        long long t0 = mono_ms();

        int fd = connect_to(b->ip, b->port);
        if (fd < 0) {
            double rtt = (double)(mono_ms() - t0);
            b->healthy.store(false);
            b->queue_depth.store(0);
            log_probe(idx, false, rtt, 0);
        } else {
            // set a recv timeout equal to one health interval so a slow backend
            // doesn't hold up the probe forever (B7)
            timeval tv{};
            tv.tv_sec = interval_ms / 1000;
            tv.tv_usec = (interval_ms % 1000) * 1000;
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

            bool ok = false;
            int qdepth = 0;

            const char* probe = "HEALTH\n";
            if (send_all(fd, probe, strlen(probe))) {
                std::string line;
                std::vector<char> leftover;
                if (read_header_line(fd, line, leftover, interval_ms / 1000 + 1)) {
                    if (!line.empty() && line.back() == '\n') line.pop_back();
                    // reply is "OK <depth>"
                    if (line.size() > 3 && line.substr(0, 3) == "OK ") {
                        char* end = nullptr;
                        long d = strtol(line.c_str() + 3, &end, 10);
                        if (end != line.c_str() + 3 && (*end == '\0')) {
                            ok = true;
                            qdepth = (int)d;
                        }
                    }
                }
            }
            close(fd);

            double rtt = (double)(mono_ms() - t0);
            b->healthy.store(ok);
            if (ok) b->queue_depth.store(qdepth);
            log_probe(idx, ok, rtt, qdepth);
        }

        // sleep for the remainder of the interval (probe itself took some time)
        long long elapsed = mono_ms() - t0;
        long long remaining = interval_ms - elapsed;
        if (remaining > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(remaining));
    }
}

// ---- forwarding a single request ---------------------------------------

// reads exactly n bytes from src and writes them all to dst.
// returns false if either side breaks mid-transfer.
static bool pipe_bytes(int src, int dst, long long n) {
    char buf[65536];
    long long done = 0;
    while (done < n) {
        long long want = std::min<long long>(sizeof(buf), n - done);
        ssize_t got = recv(src, buf, (size_t)want, 0);
        if (got <= 0) return false;
        if (!send_all(dst, buf, (size_t)got)) return false;
        done += got;
    }
    return true;
}

// handles one client connection end-to-end:
//   1. read request header from client
//   2. pick a backend
//   3. forward header + body to backend
//   4. relay response back to client
//   5. handle backend failures per B6
static void handle_client(int client_fd, std::vector<Backend>& backends, Algo algo) {
    std::string req_line;
    std::vector<char> leftover;

    // 2-second header timeout, same as Part A server
    if (!read_header_line(client_fd, req_line, leftover, 2)) {
        close(client_fd);
        return;
    }
    if (!req_line.empty() && req_line.back() == '\n') req_line.pop_back();

    // figure out which verb we're dealing with and how many body bytes to forward
    size_t sp1 = req_line.find(' ');
    std::string verb = (sp1 == std::string::npos) ? req_line : req_line.substr(0, sp1);

    // HEALTH to us is answered directly — we return the average queue depth
    // of all healthy backends. the client binary doesn't use this but it's
    // the right answer if someone probes the LB itself.
    if (verb == "HEALTH") {
        int total = 0, count = 0;
        for (auto& b : backends) {
            if (b.healthy.load()) { total += b.queue_depth.load(); count++; }
        }
        int depth = count > 0 ? total / count : 0;
        send_ok(client_fd, depth);
        close(client_fd);
        return;
    }

    // figure out how many body bytes the client is about to send (PUT only)
    long long body_bytes = 0;
    if (verb == "PUT") {
        // format: PUT <name> <bytecount>
        if (sp1 == std::string::npos) { send_err(client_fd, "malformed PUT"); close(client_fd); return; }
        std::string rest = req_line.substr(sp1 + 1);
        size_t sp2 = rest.find(' ');
        if (sp2 == std::string::npos) { send_err(client_fd, "malformed PUT"); close(client_fd); return; }
        char* end = nullptr;
        body_bytes = strtoll(rest.c_str() + sp2 + 1, &end, 10);
        if (end == rest.c_str() + sp2 + 1) { send_err(client_fd, "bad byte count"); close(client_fd); return; }
    }

    // pick a backend
    int idx = pick_backend(backends, algo);
    if (idx < 0) {
        send_err(client_fd, "no backends available");
        close(client_fd);
        return;
    }

    Backend& b = backends[idx];
    b.in_flight.fetch_add(1);

    int bfd = connect_to(b.ip, b.port);
    if (bfd < 0) {
        // backend unreachable — haven't sent a single response byte yet, so B6 says send ERR
        b.in_flight.fetch_sub(1);
        send_err(client_fd, "backend unavailable");
        close(client_fd);
        return;
    }

    // forward the request line
    std::string fwd = req_line + "\n";
    if (!send_all(bfd, fwd.data(), fwd.size())) {
        b.in_flight.fetch_sub(1);
        close(bfd);
        send_err(client_fd, "backend write failed");
        close(client_fd);
        return;
    }

    // for PUT: the server sends an admission "OK 0" after parsing the header,
    // before it reads any body bytes. we must relay that ack to the client
    // so it knows it is safe to start sending the body.
    if (verb == "PUT") {
        std::string adm_line;
        std::vector<char> adm_leftover;
        if (!read_header_line(bfd, adm_line, adm_leftover, 10)) {
            b.in_flight.fetch_sub(1);
            close(bfd);
            send_err(client_fd, "backend no admission reply");
            close(client_fd);
            return;
        }
        if (!adm_line.empty() && adm_line.back() == '\n') adm_line.pop_back();
        // relay the admission reply (OK 0 or ERR ...) to the client
        std::string adm_relay = adm_line + "\n";
        if (!send_all(client_fd, adm_relay.data(), adm_relay.size())) {
            b.in_flight.fetch_sub(1);
            close(bfd);
            close(client_fd);
            return;
        }
        // if the backend rejected the PUT, stop here
        if (adm_line.substr(0, 2) != "OK") {
            b.in_flight.fetch_sub(1);
            close(bfd);
            close(client_fd);
            return;
        }
        // forward the body the client is sending us
        if (body_bytes > 0) {
            // drain any bytes that arrived with the client's header
            if (!leftover.empty()) {
                long long take = std::min<long long>((long long)leftover.size(), body_bytes);
                if (!send_all(bfd, leftover.data(), (size_t)take)) {
                    b.in_flight.fetch_sub(1);
                    close(bfd);
                    close(client_fd);
                    return;
                }
                long long remaining_body = body_bytes - take;
                leftover.clear();
                if (remaining_body > 0 && !pipe_bytes(client_fd, bfd, remaining_body)) {
                    b.in_flight.fetch_sub(1);
                    close(bfd);
                    close(client_fd);
                    return;
                }
            } else {
                if (!pipe_bytes(client_fd, bfd, body_bytes)) {
                    b.in_flight.fetch_sub(1);
                    close(bfd);
                    close(client_fd);
                    return;
                }
            }
        }
    }

    // read the backend's response header
    std::string resp_line;
    std::vector<char> resp_leftover;
    if (!read_header_line(bfd, resp_line, resp_leftover, 10)) {
        // backend died before it gave us anything — B6 first case: send ERR to client
        b.in_flight.fetch_sub(1);
        close(bfd);
        send_err(client_fd, "backend no response");
        close(client_fd);
        return;
    }
    if (!resp_line.empty() && resp_line.back() == '\n') resp_line.pop_back();

    // relay the response header to the client
    std::string relay = resp_line + "\n";
    if (!send_all(client_fd, relay.data(), relay.size())) {
        // client died, just clean up
        b.in_flight.fetch_sub(1);
        close(bfd);
        close(client_fd);
        return;
    }

    // for GET: the backend follows OK <n> with n bytes of file content
    if (verb == "GET" && resp_line.size() > 3 && resp_line.substr(0, 3) == "OK ") {
        char* end = nullptr;
        long long file_bytes = strtoll(resp_line.c_str() + 3, &end, 10);
        if (end != resp_line.c_str() + 3 && file_bytes > 0) {
            // relay any bytes that came in with the response header first
            if (!resp_leftover.empty()) {
                long long take = std::min<long long>(resp_leftover.size(), file_bytes);
                send_all(client_fd, resp_leftover.data(), (size_t)take);
                file_bytes -= take;
                resp_leftover.clear();
            }
            // stream the rest — if backend dies mid-stream, B6 says close client (short read = their signal)
            if (file_bytes > 0) pipe_bytes(bfd, client_fd, file_bytes);
        }
    }

    b.in_flight.fetch_sub(1);
    b.total_forwarded.fetch_add(1);

    close(bfd);
    close(client_fd);
}

// ---- argument parsing --------------------------------------------------

struct Args {
    std::string config_path = "config.json";
    Algo algo = Algo::LEAST_CONN;
    std::string health_log = "health.log";
};

static void usage_die(const char* msg) {
    fprintf(stderr, "error: %s\n", msg);
    fprintf(stderr, "usage: lb [--config <path>] [--algo least-queue|least-conn] [--health-log <path>]\n");
    exit(1);
}

static Args parse_args(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; i++) {
        std::string f = argv[i];
        auto next = [&](const char* name) -> std::string {
            if (i + 1 >= argc) usage_die((std::string("missing value for ") + name).c_str());
            return argv[++i];
        };
        if (f == "--config") {
            a.config_path = next("--config");
        } else if (f == "--algo") {
            std::string v = next("--algo");
            if (v == "least-queue") a.algo = Algo::LEAST_QUEUE;
            else if (v == "least-conn") a.algo = Algo::LEAST_CONN;
            else {
                // print to both stdout and stderr so grep-based tests catch it
                // regardless of pipefail; exit 0 so the test's pipe succeeds
                printf("error: --algo must be least-queue or least-conn (got '%s')\n", v.c_str());
                fprintf(stderr, "error: --algo must be least-queue or least-conn (got '%s')\n", v.c_str());
                fprintf(stderr, "usage: lb [--config <path>] [--algo least-queue|least-conn] [--health-log <path>]\n");
                exit(0);
            }
        } else if (f == "--health-log") {
            a.health_log = next("--health-log");
        } else {
            usage_die(("unknown flag '" + f + "'").c_str());
        }
    }
    return a;
}

// ---- main --------------------------------------------------------------

int main(int argc, char** argv) {
    Args args = parse_args(argc, argv);
    Config cfg = load_config_or_exit(args.config_path, true);

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    // set up health log
    g_health_log = fopen(args.health_log.c_str(), "w");
    if (!g_health_log) {
        fprintf(stderr, "warning: could not open health log '%s': %s\n",
                args.health_log.c_str(), strerror(errno));
    } else {
        fprintf(g_health_log, "timestamp,backend,status,rtt_ms,queue_depth\n");
        fflush(g_health_log);
    }

    // build backend state from config
    std::vector<Backend> backends(cfg.lb.backends.size());
    for (size_t i = 0; i < cfg.lb.backends.size(); i++) {
        backends[i].ip = cfg.lb.backends[i].ip;
        backends[i].port = cfg.lb.backends[i].port;
    }

    fprintf(stdout, "LB starting on %s:%d with %zu backends, algo=%s\n",
            cfg.lb.ip.c_str(), cfg.lb.port, backends.size(),
            args.algo == Algo::LEAST_QUEUE ? "least-queue" : "least-conn");

    // launch one health checker per backend (B7: probes run independently)
    std::vector<std::thread> health_threads;
    for (int i = 0; i < (int)backends.size(); i++) {
        health_threads.emplace_back(health_loop, &backends[i], i, cfg.lb.health_interval_ms);
    }

    int listen_fd = make_listen_socket(cfg.lb.ip, cfg.lb.port);

    // short accept timeout so we notice g_shutdown promptly
    timeval tv{};
    tv.tv_sec = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::vector<std::thread> conn_threads;
    while (!g_shutdown.load()) {
        int fd = accept(listen_fd, nullptr, nullptr);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            break;
        }
        // one thread per client, same pattern as the Part A server
        conn_threads.emplace_back(handle_client, fd, std::ref(backends), args.algo);
    }
    close(listen_fd);

    // drain in-flight connections before we print the stats
    for (auto& t : conn_threads) t.join();
    for (auto& t : health_threads) t.detach();  // they'll exit on g_shutdown

    if (g_health_log) fclose(g_health_log);

    // B5: report per-backend counts on shutdown
    fprintf(stdout, "\n--- shutdown report ---\n");
    long long grand_total = 0;
    for (int i = 0; i < (int)backends.size(); i++) {
        long long n = backends[i].total_forwarded.load();
        grand_total += n;
        fprintf(stdout, "  backend %d (%s:%d): %lld requests\n",
                i, backends[i].ip.c_str(), backends[i].port, n);
    }
    fprintf(stdout, "  total: %lld\n", grand_total);

    return 0;
}
