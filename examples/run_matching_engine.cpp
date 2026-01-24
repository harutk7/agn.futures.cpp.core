/**
 * @file run_matching_engine.cpp
 * @brief Matching Engine server executable
 *
 * Usage: ./matching_engine --port <port> --wal-hosts "host1:port1,host2:port2"
 */

#include "matching/matching_engine.hpp"
#include <iostream>
#include <string>
#include <sstream>
#include <csignal>
#include <atomic>
#include <thread>
#include <chrono>

namespace {
    std::atomic<bool> g_running{true};

    void signal_handler(int /*signal*/) {
        g_running.store(false);
    }
}

void print_usage(const char* program) {
    std::cout << "Usage: " << program << " [options]\n"
              << "Options:\n"
              << "  --port <port>              Server port (default: 8080)\n"
              << "  --wal-hosts <hosts>        WAL servers (default: localhost:12345,localhost:12346)\n"
              << "  --async                    Use async WAL writes (no ACK wait)\n"
              << "  --help                     Show this help message\n"
              << "\n"
              << "Example:\n"
              << "  " << program << " --port 8080 --wal-hosts \"localhost:12345,localhost:12346\"\n";
}

std::vector<matching::MatchingEngine::WalServerConfig> parse_wal_hosts(const std::string& hosts) {
    std::vector<matching::MatchingEngine::WalServerConfig> result;
    std::stringstream ss(hosts);
    std::string host_port;

    while (std::getline(ss, host_port, ',')) {
        size_t colon = host_port.find(':');
        if (colon != std::string::npos) {
            matching::MatchingEngine::WalServerConfig config;
            config.host = host_port.substr(0, colon);
            config.port = static_cast<uint16_t>(std::stoi(host_port.substr(colon + 1)));
            result.push_back(config);
        }
    }

    return result;
}

int main(int argc, char* argv[]) {
    uint16_t port = 8080;
    std::string wal_hosts = "localhost:12345,localhost:12346";
    bool sync_mode = true;

    // Parse arguments
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--port" && i + 1 < argc) {
            port = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--wal-hosts" && i + 1 < argc) {
            wal_hosts = argv[++i];
        } else if (arg == "--async") {
            sync_mode = false;
        } else if (arg == "--help") {
            print_usage(argv[0]);
            return 0;
        }
    }

    // Set up signal handlers
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    auto wal_configs = parse_wal_hosts(wal_hosts);

    std::cout << "=== Matching Engine ===\n"
              << "Port: " << port << "\n"
              << "WAL Sync Mode: " << (sync_mode ? "yes" : "no") << "\n"
              << "WAL Servers:\n";

    for (const auto& config : wal_configs) {
        std::cout << "  - " << config.host << ":" << config.port << "\n";
    }
    std::cout << "=======================\n\n";

    // Create and start engine
    matching::MatchingEngine engine(port, wal_configs);
    engine.set_wal_sync_mode(sync_mode);

    if (!engine.start()) {
        std::cerr << "Failed to start Matching Engine\n";
        return 1;
    }

    std::cout << "Matching Engine is running. Press Ctrl+C to stop.\n\n";

    // Main loop - print stats periodically
    auto last_print = std::chrono::steady_clock::now();
    constexpr auto print_interval = std::chrono::seconds(5);

    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        auto now = std::chrono::steady_clock::now();
        if (now - last_print >= print_interval) {
            auto stats = engine.get_stats();

            std::cout << "[Stats] "
                      << "Received: " << stats.orders_received
                      << " | Sent to WAL: " << stats.orders_sent_to_wal
                      << " | ACKed: " << stats.orders_acked
                      << " | Failed: " << stats.orders_failed
                      << "\n";

            last_print = now;
        }
    }

    std::cout << "\nShutting down...\n";
    engine.stop();

    // Print final stats
    auto stats = engine.get_stats();

    std::cout << "\n=== Final Statistics ===\n"
              << "Total Orders Received: " << stats.orders_received << "\n"
              << "Total Orders Sent to WAL: " << stats.orders_sent_to_wal << "\n"
              << "Total Orders ACKed: " << stats.orders_acked << "\n"
              << "Total Orders Failed: " << stats.orders_failed << "\n"
              << "Total Bytes Sent: " << stats.total_bytes_sent << "\n"
              << "Total Bytes Received: " << stats.total_bytes_received << "\n"
              << "========================\n";

    return 0;
}
