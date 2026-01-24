#pragma once

#include <string>
#include <vector>
#include <future>
#include <atomic>
#include <memory>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <unordered_map>
#include "wal_protocol.hpp"
#include "net/tcp_client.hpp"

namespace wal {

class WalTcpClient {
public:
    WalTcpClient(
        const std::string& host,
        uint16_t port,
        bool enable_disk_writes = false
    );
    ~WalTcpClient();

    // Non-copyable
    WalTcpClient(const WalTcpClient&) = delete;
    WalTcpClient& operator=(const WalTcpClient&) = delete;

    // Connection management
    [[nodiscard]] bool connect();
    void disconnect();
    [[nodiscard]] bool is_connected() const noexcept;

    // Write operations (synchronous)
    [[nodiscard]] bool write_order_sync(const OrderWriteMessage& order);
    [[nodiscard]] bool write_batch_sync(const std::vector<OrderWriteMessage>& orders);

    // Write operations (async - returns future)
    [[nodiscard]] std::future<bool> write_order_async(const OrderWriteMessage& order);
    [[nodiscard]] std::future<bool> write_batch_async(const std::vector<OrderWriteMessage>& orders);

    // Fire and forget (no ACK wait)
    [[nodiscard]] bool write_order_fire_forget(const OrderWriteMessage& order);
    [[nodiscard]] bool write_batch_fire_forget(const std::vector<OrderWriteMessage>& orders);

    // Statistics request
    [[nodiscard]] bool request_stats(StatsResponseMessage& stats);

    // Heartbeat
    [[nodiscard]] bool send_heartbeat();

    // Configuration
    void set_timeout_ms(uint32_t timeout) noexcept { timeout_ms_ = timeout; }
    void set_max_retries(uint32_t retries) noexcept { max_retries_ = retries; }

    // Client stats
    struct ClientStats {
        uint64_t orders_sent{0};
        uint64_t batches_sent{0};
        uint64_t acks_received{0};
        uint64_t nacks_received{0};
        uint64_t timeouts{0};
        uint64_t bytes_sent{0};
    };
    [[nodiscard]] ClientStats get_stats() const noexcept;
    void reset_stats() noexcept;

    // Getters
    [[nodiscard]] const std::string& get_host() const noexcept { return host_; }
    [[nodiscard]] uint16_t get_port() const noexcept { return port_; }

private:
    // Internal send/receive
    bool send_frame(const std::vector<uint8_t>& frame);
    bool receive_response(uint32_t expected_sequence, int timeout_ms = -1);
    bool wait_for_ack(uint32_t sequence_number, AckMessage& ack);

    // Response handling thread
    void response_handler_loop();
    void start_response_handler();
    void stop_response_handler();

    // Members
    std::string host_;
    uint16_t port_;
    [[maybe_unused]] bool enable_disk_writes_;
    std::unique_ptr<net::TcpClient> tcp_client_;

    std::atomic<uint32_t> sequence_number_{0};
    uint32_t timeout_ms_{5000};
    uint32_t max_retries_{3};

    // Response tracking
    std::thread response_thread_;
    std::atomic<bool> response_running_{false};
    std::mutex pending_mutex_;
    std::condition_variable pending_cv_;
    std::unordered_map<uint32_t, std::promise<bool>> pending_acks_;
    std::unordered_map<uint32_t, AckMessage> received_acks_;

    // Statistics
    std::atomic<uint64_t> orders_sent_{0};
    std::atomic<uint64_t> batches_sent_{0};
    std::atomic<uint64_t> acks_received_{0};
    std::atomic<uint64_t> nacks_received_{0};
    std::atomic<uint64_t> timeouts_{0};
    std::atomic<uint64_t> bytes_sent_{0};
};

} // namespace wal
