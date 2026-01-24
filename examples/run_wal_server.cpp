/**
 * @file run_wal_server.cpp
 * @brief WAL TCP Server executable
 *
 * Usage: ./wal_server --port <port> --ring-size <bytes> --server-id <id>
 */

#include "wal/wal_tcp_server.hpp"
#include <iostream>
#include <string>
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
              << "  --port <port>         Server port (default: 12345)\n"
              << "  --ring-size <bytes>   Ring buffer size in bytes (default: 104857600 = 100MB)\n"
              << "  --server-id <id>      Server ID for logging (default: 0)\n"
              << "  --no-overwrite        Disable ring buffer overwrite\n"
              << "  --help                Show this help message\n";
}

int main(int argc, char* argv[]) {
    uint16_t port = 12345;
    size_t ring_size = 100 * 1024 * 1024;  // 100 MB
    int server_id = 0;
    bool enable_overwrite = true;

    // Parse arguments
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--port" && i + 1 < argc) {
            port = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--ring-size" && i + 1 < argc) {
            ring_size = static_cast<size_t>(std::stoll(argv[++i]));
        } else if (arg == "--server-id" && i + 1 < argc) {
            server_id = std::stoi(argv[++i]);
        } else if (arg == "--no-overwrite") {
            enable_overwrite = false;
        } else if (arg == "--help") {
            print_usage(argv[0]);
            return 0;
        }
    }

    // Set up signal handlers
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    std::cout << "=== WAL TCP Server ===\n"
              << "Port: " << port << "\n"
              << "Ring Buffer Size: " << ring_size / (1024 * 1024) << " MB\n"
              << "Server ID: " << server_id << "\n"
              << "Overwrite Enabled: " << (enable_overwrite ? "yes" : "no") << "\n"
              << "======================\n\n";

    // Create and start server
    wal::WalTcpServer server(port, ring_size, enable_overwrite, server_id);

    if (!server.start()) {
        std::cerr << "Failed to start WAL server\n";
        return 1;
    }

    std::cout << "WAL Server " << server_id << " is running. Press Ctrl+C to stop.\n\n";

    // Main loop - print stats periodically
    auto last_print = std::chrono::steady_clock::now();
    constexpr auto print_interval = std::chrono::seconds(5);

    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        auto now = std::chrono::steady_clock::now();
        if (now - last_print >= print_interval) {
            auto server_stats = server.get_server_stats();
            auto ring_stats = server.get_ring_stats();

            std::cout << "[Stats] "
                      << "Orders: " << server_stats.orders_received
                      << " | Batches: " << server_stats.batches_received
                      << " | ACKs: " << server_stats.acks_sent
                      << " | NACKs: " << server_stats.nacks_sent
                      << " | Ring Written: " << ring_stats.bytes_written / 1024 << " KB"
                      << " | Clients: " << server.get_connected_clients()
                      << "\n";

            last_print = now;
        }
    }

    std::cout << "\nShutting down...\n";
    server.stop();

    // Print final stats
    auto server_stats = server.get_server_stats();
    auto ring_stats = server.get_ring_stats();

    std::cout << "\n=== Final Statistics ===\n"
              << "Total Orders Received: " << server_stats.orders_received << "\n"
              << "Total Batches Received: " << server_stats.batches_received << "\n"
              << "Total ACKs Sent: " << server_stats.acks_sent << "\n"
              << "Total NACKs Sent: " << server_stats.nacks_sent << "\n"
              << "Ring Buffer Writes: " << ring_stats.write_count << "\n"
              << "Ring Buffer Bytes Written: " << ring_stats.bytes_written << "\n"
              << "Ring Buffer Overwrites: " << ring_stats.overwrite_count << "\n"
              << "========================\n";

    return 0;
}
