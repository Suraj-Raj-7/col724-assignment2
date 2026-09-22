// Placeholder so that "make" works from day one. The real server replaces this.
#include <iostream>
#include <string>

#include "config.h"

int main(int argc, char** argv) {
    std::string cfg_path = "config.json";
    for (int i = 1; i + 1 < argc; i++) {
        if (std::string(argv[i]) == "--config") {
            cfg_path = argv[i + 1];
        }
    }
    Config cfg = load_config_or_exit(cfg_path, false);
    std::cout << "config ok, server " << cfg.server.ip << ":" << cfg.server.port
              << ", " << cfg.server.server_threads << " worker threads\n";
    std::cerr << "server is not written yet\n";
    return 1;
}
