#include "config.h"

#include <arpa/inet.h>

#include <cstdlib>
#include <fstream>
#include <iostream>

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace {

std::string join(const std::string& parent, const std::string& key) {
    return parent.empty() ? key : parent + "." + key;
}

json need(const json& obj, const std::string& parent, const std::string& key) {
    auto it = obj.find(key);
    if (it == obj.end()) {
        throw ConfigError("missing required field '" + join(parent, key) + "'");
    }
    return *it;
}

json need_object(const json& obj, const std::string& parent, const std::string& key) {
    json v = need(obj, parent, key);
    if (!v.is_object()) {
        throw ConfigError("field '" + join(parent, key) + "' must be an object");
    }
    return v;
}

std::string need_ip(const json& obj, const std::string& parent, const std::string& key) {
    json v = need(obj, parent, key);
    if (!v.is_string()) {
        throw ConfigError("field '" + join(parent, key) + "' must be a string");
    }
    std::string s = v.get<std::string>();
    in_addr tmp;
    if (inet_pton(AF_INET, s.c_str(), &tmp) != 1) {
        throw ConfigError("field '" + join(parent, key) + "' is not a valid IPv4 address");
    }
    return s;
}

int need_int(const json& obj, const std::string& parent, const std::string& key, int lo, int hi) {
    json v = need(obj, parent, key);
    if (!v.is_number_integer()) {
        throw ConfigError("field '" + join(parent, key) + "' must be an integer");
    }
    long long x = v.get<long long>();
    if (x < lo || x > hi) {
        throw ConfigError("field '" + join(parent, key) + "' must be between " +
                          std::to_string(lo) + " and " + std::to_string(hi));
    }
    return static_cast<int>(x);
}

int need_port(const json& obj, const std::string& parent, const std::string& key) {
    return need_int(obj, parent, key, 1, 65535);
}

}  // namespace

Config load_config(const std::string& path, bool need_lb) {
    std::ifstream in(path);
    if (!in) {
        throw ConfigError("cannot open config file '" + path + "'");
    }

    json root;
    try {
        root = json::parse(in);
    } catch (const json::parse_error& e) {
        throw ConfigError("malformed JSON in '" + path + "': " + e.what());
    }
    if (!root.is_object()) {
        throw ConfigError("config file '" + path + "' must contain a JSON object");
    }

    Config cfg;

    const json& s = need_object(root, "", "server");
    cfg.server.ip = need_ip(s, "server", "ip");
    cfg.server.port = need_port(s, "server", "port");
    cfg.server.server_threads = need_int(s, "server", "server_threads", 1, 1024);
    cfg.server.client_threads = need_int(s, "server", "client_threads", 1, 1024);

    if (need_lb) {
        const json& lb = need_object(root, "", "load_balancer");
        cfg.lb.ip = need_ip(lb, "load_balancer", "ip");
        cfg.lb.port = need_port(lb, "load_balancer", "port");
        cfg.lb.health_interval_ms = need_int(lb, "load_balancer", "health_interval_ms", 1, 3600000);

        const json& b = need(lb, "load_balancer", "backends");
        if (!b.is_array()) {
            throw ConfigError("field 'load_balancer.backends' must be an array");
        }
        if (b.size() != 4) {
            throw ConfigError("field 'load_balancer.backends' must have exactly 4 entries");
        }
        for (size_t i = 0; i < b.size(); i++) {
            std::string where = "load_balancer.backends[" + std::to_string(i) + "]";
            if (!b[i].is_object()) {
                throw ConfigError("field '" + where + "' must be an object");
            }
            Endpoint e;
            e.ip = need_ip(b[i], where, "ip");
            e.port = need_port(b[i], where, "port");
            cfg.lb.backends.push_back(e);
        }
        cfg.has_lb = true;
    }

    return cfg;
}

Config load_config_or_exit(const std::string& path, bool need_lb) {
    try {
        return load_config(path, need_lb);
    } catch (const ConfigError& e) {
        std::cerr << "error: " << e.what() << "\n";
        std::exit(1);
    }
}
