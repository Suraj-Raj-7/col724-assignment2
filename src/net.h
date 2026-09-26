#ifndef NET_H
#define NET_H

#include <cstddef>
#include <string>
#include <vector>

// Connects to ip:port. Returns the socket fd, or -1 on failure (the
// caller decides what a failed connection means for it, a client GET
// treats it differently than a load-mode worker thread would).
int connect_to(const std::string& ip, int port);

// Creates, binds and listens on ip:port. Sets SO_REUSEADDR (A26, so a
// restarted server can rebind immediately). Exits the process with an
// error message on failure, since there is no sensible way to run
// without a working listening socket.
int make_listen_socket(const std::string& ip, int port);

// Sends exactly len bytes, loops over short writes (A6 allows this).
// Returns false if the connection breaks partway through.
bool send_all(int fd, const void* buf, size_t len);

// Reads exactly len bytes into buf, first draining `leftover` (bytes
// the header read already pulled off the socket), then recv()ing the
// rest. Returns false on a closed connection or error.
bool recv_exact(int fd, void* buf, size_t len, std::vector<char>& leftover);

// Reads one line (up to and including '\n') off the socket, with a
// receive timeout so a client that connects and sends nothing cannot
// pin this thread forever (A5). Any bytes read past the '\n' are
// returned in `leftover`, since one recv() can return the header and
// the start of the body together. Returns false on timeout, a closed
// connection, or a line longer than a sane header should ever be.
bool read_header_line(int fd, std::string& line, std::vector<char>& leftover,
                       int timeout_sec);

// Sends "ERR <reason>\n" and closes fd. reason must not contain '\n'.
void send_err(int fd, const std::string& reason);

// Sends "OK <n>\n".
bool send_ok(int fd, long long n);

#endif
