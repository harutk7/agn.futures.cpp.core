#pragma once

#include <memory>
#include <thread>
#include <atomic>
#include <vector>
#include <string>
#include <mutex>
#include "wal/wal_tcp_client.hpp"
#include "wal/wal_protocol.hpp"
#include "net/tcp_server.hpp"

namespace matching {

class MatchingEngine {
public:
    struct WalServerConfig {
        std::string host;
        uint16_t port;
    };

    MatchingEngine(
        uint16_t port,
        const std::vector<WalServerConfig>& wal_servers
    );
    ~MatchingEngine();

    // Non-copyable
    MatchingEngine(const MatchingEngine&) = delete;
    MatchingEngine& operator=(const MatchingEngine&) = delete;

    // Server lifecycle
    [[nodiscard]] bool start();
    void stop();
    [[nodiscard]] bool is_running() const noexcept;

    // Statistics
    struct Stats {
        uint64_t orders_received{0};
        uint64_t orders_sent_to_wal{0};
        uint64_t orders_acked{0};
        uint64_t orders_failed{0};
        uint64_t total_bytes_sent{0};
        uint64_t total_bytes_received{0};
    };
    [[nodiscard]] Stats get_stats() const noexcept;
    void reset_stats() noexcept;

    // Direct order submission (for benchmarking)
    [[nodiscard]] bool submit_order(const wal::OrderWriteMessage& order);
    [[nodiscard]] bool submit_batch(const std::vector<wal::OrderWriteMessage>& orders);

    // Configuration
    void set_wal_sync_mode(bool sync) noexcept { wal_sync_mode_ = sync; }
    [[nodiscard]] uint16_t get_port() const noexcept { return port_; }
    [[nodiscard]] size_t get_wal_server_count() const noexcept { return wal_clients_.size(); }

private:
    // Client handler
    void handle_client(int client_socket, int client_id);

    // Order processing
    void process_order(const wal::OrderWriteMessage& order);
    bool send_to_wal(const wal::OrderWriteMessage& order);
    bool send_batch_to_wal(const std::vector<wal::OrderWriteMessage>& orders);

    // Load balancing
    [[nodiscard]] size_t select_wal_server() noexcept;

    // Members
    uint16_t port_;
    std::vector<std::unique_ptr<wal::WalTcpClient>> wal_clients_;
    std::unique_ptr<net::TcpServer> tcp_server_;

    std::atomic<bool> wal_sync_mode_{true};
    std::atomic<size_t> next_wal_server_{0};

    // Statistics
    std::atomic<uint64_t> orders_received_{0};
    std::atomic<uint64_t> orders_sent_to_wal_{0};
    std::atomic<uint64_t> orders_acked_{0};
    std::atomic<uint64_t> orders_failed_{0};
    std::atomic<uint64_t> total_bytes_sent_{0};
    std::atomic<uint64_t> total_bytes_received_{0};
};

} // namespace matching
