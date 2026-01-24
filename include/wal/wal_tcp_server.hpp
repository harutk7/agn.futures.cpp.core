#pragma once

#include <string>
#include <thread>
#include <atomic>
#include <memory>
#include <functional>
#include <mutex>
#include <vector>
#include <unordered_map>
#include "ring_buffer.hpp"
#include "wal_protocol.hpp"
#include "net/tcp_server.hpp"

namespace wal {

class WalTcpServer {
public:
    using WriteCallback = std::function<void(const OrderWriteMessage&, int client_id)>;

    WalTcpServer(
        uint16_t port,
        size_t ring_buffer_capacity,
        bool enable_overwrite = true,
        int server_id = 0
    );
    ~WalTcpServer();

    // Non-copyable
    WalTcpServer(const WalTcpServer&) = delete;
    WalTcpServer& operator=(const WalTcpServer&) = delete;

    // Server lifecycle
    [[nodiscard]] bool start();
    void stop();
    [[nodiscard]] bool is_running() const noexcept;

    // Configuration
    void set_write_callback(WriteCallback cb) { write_callback_ = std::move(cb); }
    [[nodiscard]] size_t get_connected_clients() const noexcept;

    // Statistics
    [[nodiscard]] RingBuffer::Stats get_ring_stats() const noexcept;

    // Additional stats
    struct ServerStats {
        uint64_t orders_received{0};
        uint64_t batches_received{0};
        uint64_t heartbeats_received{0};
        uint64_t acks_sent{0};
        uint64_t nacks_sent{0};
    };
    [[nodiscard]] ServerStats get_server_stats() const noexcept;
    [[nodiscard]] int get_server_id() const noexcept { return server_id_; }
    [[nodiscard]] uint16_t get_port() const noexcept { return port_; }

private:
    // Client handler
    void handle_client(int client_socket, int client_id);

    // Message handling
    void handle_message(int client_socket, int client_id, const uint8_t* data, size_t size);
    void handle_order_write(int client_socket, int client_id, const OrderWriteMessage& msg, uint32_t sequence);
    void handle_batch_write(int client_socket, int client_id, const BatchWriteHeader& header,
                           const uint8_t* orders_data, size_t orders_size, uint32_t sequence);
    void handle_heartbeat(int client_socket, uint32_t sequence);
    void handle_stats_request(int client_socket, uint32_t sequence);

    // Response sending
    void send_ack(int client_socket, uint32_t sequence, uint64_t ring_pos, uint64_t bytes_avail);
    void send_nack(int client_socket, uint32_t sequence, WalErrorCode error_code, const char* error_msg);
    void send_stats_response(int client_socket, uint32_t sequence);
    void send_heartbeat_ack(int client_socket, uint32_t sequence);

    // Members
    uint16_t port_;
    int server_id_;
    std::unique_ptr<RingBuffer> ring_buffer_;
    std::unique_ptr<net::TcpServer> tcp_server_;

    std::atomic<uint64_t> orders_received_{0};
    std::atomic<uint64_t> batches_received_{0};
    std::atomic<uint64_t> heartbeats_received_{0};
    std::atomic<uint64_t> acks_sent_{0};
    std::atomic<uint64_t> nacks_sent_{0};

    WriteCallback write_callback_;
    std::mutex send_mutex_;  // Protect concurrent sends to same client
};

} // namespace wal
