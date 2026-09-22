// Placeholder so that "make" works from day one. The real client replaces this.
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
    std::cout << "config ok, target " << cfg.server.ip << ":" << cfg.server.port
              << ", " << cfg.server.client_threads << " client threads\n";
    std::cerr << "client is not written yet\n";
    return 1;
}
