#ifndef CONFIG_H
#define CONFIG_H

#include <stdexcept>
#include <string>
#include <vector>

struct Endpoint {
    std::string ip;
    int port = 0;
};

struct ServerConfig {
    std::string ip;
    int port = 0;
    int server_threads = 0;
    int client_threads = 0;
};

struct LbConfig {
    std::string ip;
    int port = 0;
    int health_interval_ms = 0;
    std::vector<Endpoint> backends;
};

struct Config {
    ServerConfig server;
    LbConfig lb;
    bool has_lb = false;
};

class ConfigError : public std::runtime_error {
public:
    explicit ConfigError(const std::string& msg) : std::runtime_error(msg) {}
};

// Reads and checks the config file. The load_balancer section is only
// looked at when need_lb is true (Part B), Part A needs just "server".
Config load_config(const std::string& path, bool need_lb);

// Same as load_config, but on failure prints "error: <message>" to stderr
// and exits with status 1. Server and client use this one.
Config load_config_or_exit(const std::string& path, bool need_lb);

#endif
