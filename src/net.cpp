#include "net.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr size_t kMaxHeaderLen = 8192;  // a request line has no business being longer
}

int connect_to(const std::string& ip, int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int make_listen_socket(const std::string& ip, int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        std::exit(1);
    }

    int yes = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0) {
        perror("setsockopt SO_REUSEADDR");
        std::exit(1);
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        fprintf(stderr, "error: bad listen address '%s'\n", ip.c_str());
        std::exit(1);
    }

    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        perror("bind");
        std::exit(1);
    }
    if (listen(fd, 128) < 0) {
        perror("listen");
        std::exit(1);
    }
    return fd;
}

bool send_all(int fd, const void* buf, size_t len) {
    const char* p = static_cast<const char*>(buf);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool recv_exact(int fd, void* buf, size_t len, std::vector<char>& leftover) {
    char* p = static_cast<char*>(buf);
    size_t got = 0;

    // Use up whatever the header read already pulled off the socket first.
    if (!leftover.empty()) {
        size_t take = std::min(leftover.size(), len);
        std::memcpy(p, leftover.data(), take);
        got += take;
        leftover.erase(leftover.begin(), leftover.begin() + static_cast<long>(take));
    }

    while (got < len) {
        ssize_t n = recv(fd, p + got, len - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;  // client closed early
        got += static_cast<size_t>(n);
    }
    return true;
}

bool read_header_line(int fd, std::string& line, std::vector<char>& leftover,
                       int timeout_sec) {
    line.clear();
    leftover.clear();

    timeval tv{};
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char buf[4096];
    while (true) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;  // timeout (EAGAIN/EWOULDBLOCK) or other error
        }
        if (n == 0) return false;  // closed before sending a full line

        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                line.append(buf, static_cast<size_t>(i) + 1);
                leftover.assign(buf + i + 1, buf + n);
                return true;
            }
        }
        line.append(buf, static_cast<size_t>(n));
        if (line.size() > kMaxHeaderLen) return false;
    }
}

void send_err(int fd, const std::string& reason) {
    std::string msg = "ERR " + reason + "\n";
    send_all(fd, msg.data(), msg.size());
}

bool send_ok(int fd, long long n) {
    std::string msg = "OK " + std::to_string(n) + "\n";
    return send_all(fd, msg.data(), msg.size());
}
