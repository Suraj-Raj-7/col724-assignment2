#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "net.h"

namespace {

void usage_error(const std::string& msg) {
    fprintf(stderr, "error: %s\n", msg.c_str());
    std::exit(1);
}

// The client only ever sends the base name on the wire (A2: "the
// client sends only its base name on the wire"), never the full local
// path, since the server has no idea about our filesystem layout.
std::string base_name(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

// Reads a whole reply line off the socket. A client has no A5-style
// admission concern, so a plain, fairly generous timeout is enough to
// stop it from hanging forever on a dead connection.
bool read_reply(int fd, std::string& line, std::vector<char>& leftover) {
    return read_header_line(fd, line, leftover, 15);
}

// Splits "OK <n>" or "ERR <reason>" into its two halves. ok is set to
// whether the verb was OK. For OK, value holds the parsed number. For
// ERR, reason holds everything after "ERR ".
struct Reply {
    bool ok = false;
    long long value = 0;
    std::string reason;
};

Reply parse_reply(std::string line) {
    if (!line.empty() && line.back() == '\n') line.pop_back();
    Reply r;
    size_t sp = line.find(' ');
    std::string verb = (sp == std::string::npos) ? line : line.substr(0, sp);
    std::string rest = (sp == std::string::npos) ? "" : line.substr(sp + 1);
    if (verb == "OK") {
        r.ok = true;
        r.value = std::atoll(rest.c_str());
    } else {
        r.ok = false;
        r.reason = rest.empty() ? "malformed reply" : rest;
    }
    return r;
}

// ---- put ---------------------------------------------------------------

// Uploads local_path under its base name. Returns true on success.
// This is also used, unchanged, by load mode's seeding step and by the
// random PUTs it issues during the timed run.
bool do_put(const ServerConfig& sc, const std::string& local_path, bool verbose) {
    FILE* f = fopen(local_path.c_str(), "rb");
    if (!f) {
        fprintf(stderr, "error: cannot open local file '%s'\n", local_path.c_str());
        return false;
    }
    fseek(f, 0, SEEK_END);
    long long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<char> body(static_cast<size_t>(size));
    if (size > 0 && fread(body.data(), 1, body.size(), f) != body.size()) {
        fprintf(stderr, "error: short read on '%s'\n", local_path.c_str());
        fclose(f);
        return false;
    }
    fclose(f);

    std::string name = base_name(local_path);

    int fd = connect_to(sc.ip, sc.port);
    if (fd < 0) {
        fprintf(stderr, "error: cannot connect to server\n");
        return false;
    }

    std::string header = "PUT " + name + " " + std::to_string(size) + "\n";
    if (!send_all(fd, header.data(), header.size())) {
        close(fd);
        return false;
    }

    std::string line;
    std::vector<char> leftover;
    if (!read_reply(fd, line, leftover)) {
        close(fd);
        return false;
    }
    Reply r1 = parse_reply(line);
    if (!r1.ok) {
        fprintf(stderr, "PUT %s: %s\n", name.c_str(), r1.reason.c_str());
        close(fd);
        return false;
    }

    if (size > 0 && !send_all(fd, body.data(), body.size())) {
        close(fd);
        return false;
    }

    if (!read_reply(fd, line, leftover)) {
        close(fd);
        return false;
    }
    Reply r2 = parse_reply(line);
    close(fd);
    if (!r2.ok) {
        fprintf(stderr, "PUT %s: %s\n", name.c_str(), r2.reason.c_str());
        return false;
    }
    if (verbose) printf("PUT %s (%lld bytes) ok\n", name.c_str(), size);
    return true;
}

// ---- get -----------------------------------------------------------------

// Downloads name into the current directory under that same name (A3).
bool do_get(const ServerConfig& sc, const std::string& name, bool verbose) {
    int fd = connect_to(sc.ip, sc.port);
    if (fd < 0) {
        fprintf(stderr, "error: cannot connect to server\n");
        return false;
    }

    std::string header = "GET " + name + "\n";
    if (!send_all(fd, header.data(), header.size())) {
        close(fd);
        return false;
    }

    std::string line;
    std::vector<char> leftover;
    if (!read_reply(fd, line, leftover)) {
        close(fd);
        return false;
    }
    Reply r = parse_reply(line);
    if (!r.ok) {
        fprintf(stderr, "GET %s: %s\n", name.c_str(), r.reason.c_str());
        close(fd);
        return false;
    }

    long long size = r.value;
    std::vector<char> data(static_cast<size_t>(size));
    if (size > 0 && !recv_exact(fd, data.data(), data.size(), leftover)) {
        fprintf(stderr, "GET %s: connection closed before all bytes arrived\n", name.c_str());
        close(fd);
        return false;
    }
    close(fd);

    FILE* out = fopen(name.c_str(), "wb");
    if (!out) {
        fprintf(stderr, "error: cannot write local file '%s'\n", name.c_str());
        return false;
    }
    if (size > 0) fwrite(data.data(), 1, data.size(), out);
    fclose(out);
    if (verbose) printf("GET %s (%lld bytes) ok\n", name.c_str(), size);
    return true;
}

// ---- load ------------------------------------------------------------------

// Lists the plain files directly inside dir (not recursive, matches
// what a "workload directory" of test files means here).
std::vector<std::string> list_files(const std::string& dir) {
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) usage_error("cannot open workload directory '" + dir + "'");
    dirent* entry;
    while ((entry = readdir(d)) != nullptr) {
        std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        std::string full = dir + "/" + name;
        struct stat st{};
        if (stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            out.push_back(full);
        }
    }
    closedir(d);
    return out;
}

// One load-mode worker thread. Pulls request numbers from a shared
// counter until N have been issued in total (A4: "a shared counter
// across client threads concurrent threads"). Closed loop: this
// thread only asks for the next request after the current one's
// response has fully arrived, since do_get/do_put don't return until
// the whole exchange (including the final OK/ERR) is done.
void load_worker(const ServerConfig& sc, const std::vector<std::string>& files,
                  long long total, std::atomic<long long>& issued, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<size_t> file_pick(0, files.size() - 1);
    std::bernoulli_distribution op_pick(0.5);  // A4: equal probability GET or PUT

    while (issued.fetch_add(1) < total) {
        const std::string& path = files[file_pick(rng)];
        if (op_pick(rng)) {
            do_get(sc, base_name(path), false);
        } else {
            do_put(sc, path, false);
        }
    }
}

// A4: seed once (PUT every workload file, not counted in metrics),
// then fire N requests across client_threads concurrent threads.
// load reports nothing itself, since A4 says every number in the
// report comes from the server's CSV.
void do_load(const Config& cfg, const std::string& dir, long long requests) {
    std::vector<std::string> files = list_files(dir);
    if (files.empty()) usage_error("workload directory '" + dir + "' has no files");

    printf("seeding %zu files...\n", files.size());
    for (const auto& f : files) {
        if (!do_put(cfg.server, f, false)) {
            fprintf(stderr, "warning: seeding '%s' failed\n", f.c_str());
        }
    }
    printf("seeding done, issuing %lld requests across %d threads\n", requests,
           cfg.server.client_threads);

    std::atomic<long long> issued{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < cfg.server.client_threads; i++) {
        unsigned seed = static_cast<unsigned>(time(nullptr)) ^ static_cast<unsigned>(i * 2654435761u);
        threads.emplace_back(load_worker, cfg.server, std::cref(files), requests,
                              std::ref(issued), seed);
    }
    for (auto& t : threads) t.join();
    printf("load done\n");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        usage_error("usage: client <put|get|load> <target> [--config path] [--requests N]");
    }

    std::string op = argv[1];
    std::string target = argv[2];
    std::string config_path = "config.json";
    long long requests = -1;
    bool requests_given = false;

    for (int i = 3; i < argc; i++) {
        std::string flag = argv[i];
        if (flag == "--config") {
            if (i + 1 >= argc) usage_error("missing value for --config");
            config_path = argv[++i];
        } else if (flag == "--requests") {
            if (i + 1 >= argc) usage_error("missing value for --requests");
            char* end = nullptr;
            requests = std::strtoll(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || requests <= 0) {
                usage_error("--requests must be a positive integer");
            }
            requests_given = true;
        } else {
            usage_error("unknown flag '" + flag + "'");
        }
    }

    if (op == "load" && !requests_given) usage_error("--requests is required for load");
    if (op != "load" && requests_given) usage_error("--requests is only accepted for load");
    if (op != "put" && op != "get" && op != "load") {
        usage_error("unknown operation '" + op + "', expected put, get or load");
    }

    Config cfg = load_config_or_exit(config_path, false);

    bool ok = true;
    if (op == "put") {
        ok = do_put(cfg.server, target, true);
    } else if (op == "get") {
        ok = do_get(cfg.server, target, true);
    } else {
        do_load(cfg, target, requests);
    }

    return ok ? 0 : 1;
}
