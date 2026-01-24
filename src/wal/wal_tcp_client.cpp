#include "wal/wal_tcp_client.hpp"
#include "net/socket_utils.hpp"
#include <iostream>
#include <cstring>
#include <chrono>

namespace wal {

WalTcpClient::WalTcpClient(
    const std::string& host,
    uint16_t port,
    bool enable_disk_writes
)
    : host_(host)
    , port_(port)
    , enable_disk_writes_(enable_disk_writes)
    , tcp_client_(std::make_unique<net::TcpClient>(host, port))
{
}

WalTcpClient::~WalTcpClient() {
    disconnect();
}

bool WalTcpClient::connect() {
    if (tcp_client_->is_connected()) {
        return true;
    }

    bool connected = tcp_client_->connect();
    if (connected) {
        start_response_handler();
    }
    return connected;
}

void WalTcpClient::disconnect() {
    stop_response_handler();
    tcp_client_->disconnect();
}

bool WalTcpClient::is_connected() const noexcept {
    return tcp_client_->is_connected();
}

bool WalTcpClient::send_frame(const std::vector<uint8_t>& frame) {
    if (!tcp_client_->is_connected()) {
        return false;
    }

    bool sent = tcp_client_->send(frame);
    if (sent) {
        bytes_sent_.fetch_add(frame.size(), std::memory_order_relaxed);
    }
    return sent;
}

bool WalTcpClient::wait_for_ack(uint32_t sequence_number, AckMessage& ack) {
    std::unique_lock<std::mutex> lock(pending_mutex_);

    // Check if already received
    auto it = received_acks_.find(sequence_number);
    if (it != received_acks_.end()) {
        ack = it->second;
        received_acks_.erase(it);
        return true;
    }

    // Wait for it
    std::promise<bool> promise;
    auto future = promise.get_future();
    pending_acks_[sequence_number] = std::move(promise);
    lock.unlock();

    // Wait with timeout
    auto status = future.wait_for(std::chrono::milliseconds(timeout_ms_));
    if (status == std::future_status::timeout) {
        timeouts_.fetch_add(1, std::memory_order_relaxed);
        lock.lock();
        pending_acks_.erase(sequence_number);
        return false;
    }

    lock.lock();
    it = received_acks_.find(sequence_number);
    if (it != received_acks_.end()) {
        ack = it->second;
        received_acks_.erase(it);
        return future.get();
    }

    return future.get();
}

bool WalTcpClient::write_order_sync(const OrderWriteMessage& order) {
    uint32_t seq = sequence_number_.fetch_add(1, std::memory_order_relaxed);

    auto frame = WalProtocol::serialize(WalMessageType::ORDER_WRITE, seq, order);

    if (!send_frame(frame)) {
        return false;
    }

    orders_sent_.fetch_add(1, std::memory_order_relaxed);

    AckMessage ack;
    if (wait_for_ack(seq, ack)) {
        acks_received_.fetch_add(1, std::memory_order_relaxed);
        return ack.status == 0;
    }

    return false;
}

bool WalTcpClient::write_batch_sync(const std::vector<OrderWriteMessage>& orders) {
    if (orders.empty()) {
        return true;
    }

    uint32_t seq = sequence_number_.fetch_add(1, std::memory_order_relaxed);

    auto now = std::chrono::high_resolution_clock::now();
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();

    BatchWriteHeader batch_header;
    batch_header.sequence_number = seq;
    batch_header.order_count = static_cast<uint16_t>(orders.size());
    batch_header.timestamp_ns = static_cast<uint64_t>(ns);

    auto frame = WalProtocol::serialize_batch(seq, batch_header, orders);

    if (!send_frame(frame)) {
        return false;
    }

    orders_sent_.fetch_add(orders.size(), std::memory_order_relaxed);
    batches_sent_.fetch_add(1, std::memory_order_relaxed);

    AckMessage ack;
    if (wait_for_ack(seq, ack)) {
        acks_received_.fetch_add(1, std::memory_order_relaxed);
        return ack.status == 0;
    }

    return false;
}

std::future<bool> WalTcpClient::write_order_async(const OrderWriteMessage& order) {
    return std::async(std::launch::async, [this, order]() {
        return write_order_sync(order);
    });
}

std::future<bool> WalTcpClient::write_batch_async(const std::vector<OrderWriteMessage>& orders) {
    return std::async(std::launch::async, [this, orders]() {
        return write_batch_sync(orders);
    });
}

bool WalTcpClient::write_order_fire_forget(const OrderWriteMessage& order) {
    uint32_t seq = sequence_number_.fetch_add(1, std::memory_order_relaxed);
    auto frame = WalProtocol::serialize(WalMessageType::ORDER_WRITE, seq, order);

    if (!send_frame(frame)) {
        return false;
    }

    orders_sent_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool WalTcpClient::write_batch_fire_forget(const std::vector<OrderWriteMessage>& orders) {
    if (orders.empty()) {
        return true;
    }

    uint32_t seq = sequence_number_.fetch_add(1, std::memory_order_relaxed);

    auto now = std::chrono::high_resolution_clock::now();
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();

    BatchWriteHeader batch_header;
    batch_header.sequence_number = seq;
    batch_header.order_count = static_cast<uint16_t>(orders.size());
    batch_header.timestamp_ns = static_cast<uint64_t>(ns);

    auto frame = WalProtocol::serialize_batch(seq, batch_header, orders);

    if (!send_frame(frame)) {
        return false;
    }

    orders_sent_.fetch_add(orders.size(), std::memory_order_relaxed);
    batches_sent_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool WalTcpClient::request_stats(StatsResponseMessage& stats) {
    uint32_t seq = sequence_number_.fetch_add(1, std::memory_order_relaxed);

    // Empty payload for stats request
    uint8_t dummy{0};
    auto frame = WalProtocol::serialize(WalMessageType::STATS_REQUEST, seq, dummy);

    if (!send_frame(frame)) {
        return false;
    }

    // Wait for response (using ACK mechanism, though it's really a stats response)
    // We need to handle this differently...
    // For simplicity, we'll do a blocking receive here

    int socket_fd = tcp_client_->get_socket();
    std::vector<uint8_t> buffer(sizeof(FrameHeader) + sizeof(StatsResponseMessage) + sizeof(uint32_t));

    ssize_t received = net::SocketUtils::recv_with_timeout(socket_fd, buffer.data(), buffer.size(), static_cast<int>(timeout_ms_));
    if (received < static_cast<ssize_t>(sizeof(FrameHeader))) {
        return false;
    }

    auto header_opt = WalProtocol::parse_header(std::span<const uint8_t>(buffer));
    if (!header_opt || header_opt->type != WalMessageType::STATS_RESPONSE) {
        return false;
    }

    std::memcpy(&stats, buffer.data() + sizeof(FrameHeader), sizeof(stats));
    return true;
}

bool WalTcpClient::send_heartbeat() {
    uint32_t seq = sequence_number_.fetch_add(1, std::memory_order_relaxed);

    auto now = std::chrono::high_resolution_clock::now();
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();

    HeartbeatMessage hb;
    hb.timestamp_ns = static_cast<uint64_t>(ns);

    auto frame = WalProtocol::serialize(WalMessageType::HEARTBEAT, seq, hb);
    return send_frame(frame);
}

WalTcpClient::ClientStats WalTcpClient::get_stats() const noexcept {
    ClientStats stats;
    stats.orders_sent = orders_sent_.load(std::memory_order_acquire);
    stats.batches_sent = batches_sent_.load(std::memory_order_acquire);
    stats.acks_received = acks_received_.load(std::memory_order_acquire);
    stats.nacks_received = nacks_received_.load(std::memory_order_acquire);
    stats.timeouts = timeouts_.load(std::memory_order_acquire);
    stats.bytes_sent = bytes_sent_.load(std::memory_order_acquire);
    return stats;
}

void WalTcpClient::reset_stats() noexcept {
    orders_sent_.store(0, std::memory_order_release);
    batches_sent_.store(0, std::memory_order_release);
    acks_received_.store(0, std::memory_order_release);
    nacks_received_.store(0, std::memory_order_release);
    timeouts_.store(0, std::memory_order_release);
    bytes_sent_.store(0, std::memory_order_release);
}

void WalTcpClient::start_response_handler() {
    if (response_running_.load()) {
        return;
    }

    response_running_.store(true);
    response_thread_ = std::thread(&WalTcpClient::response_handler_loop, this);
}

void WalTcpClient::stop_response_handler() {
    response_running_.store(false);
    pending_cv_.notify_all();

    if (response_thread_.joinable()) {
        response_thread_.join();
    }

    // Clear pending acks
    std::lock_guard<std::mutex> lock(pending_mutex_);
    for (auto& [seq, promise] : pending_acks_) {
        try {
            promise.set_value(false);
        } catch (...) {}
    }
    pending_acks_.clear();
    received_acks_.clear();
}

void WalTcpClient::response_handler_loop() {
    std::vector<uint8_t> buffer(65536);
    std::vector<uint8_t> pending_data;

    while (response_running_.load() && tcp_client_->is_connected()) {
        int socket_fd = tcp_client_->get_socket();

        int poll_result = net::SocketUtils::poll_read(socket_fd, 100);
        if (poll_result < 0) {
            break;  // Error
        }
        if (poll_result == 0) {
            continue;  // Timeout
        }

        ssize_t received = ::recv(socket_fd, buffer.data(), buffer.size(), 0);
        if (received <= 0) {
            break;  // Connection closed or error
        }

        pending_data.insert(pending_data.end(), buffer.begin(), buffer.begin() + received);

        // Process complete frames
        while (pending_data.size() >= sizeof(FrameHeader)) {
            auto header_opt = WalProtocol::parse_header(std::span<const uint8_t>(pending_data));
            if (!header_opt) {
                pending_data.erase(pending_data.begin());
                continue;
            }

            const auto& header = *header_opt;
            size_t frame_size = WalProtocol::get_frame_size(header);

            if (pending_data.size() < frame_size) {
                break;
            }

            // Process response
            switch (header.type) {
                case WalMessageType::ACK: {
                    AckMessage ack;
                    std::memcpy(&ack, pending_data.data() + sizeof(FrameHeader), sizeof(ack));

                    std::lock_guard<std::mutex> lock(pending_mutex_);
                    received_acks_[ack.sequence_number] = ack;

                    auto it = pending_acks_.find(ack.sequence_number);
                    if (it != pending_acks_.end()) {
                        try {
                            it->second.set_value(true);
                        } catch (...) {}
                        pending_acks_.erase(it);
                    }
                    break;
                }
                case WalMessageType::NACK: {
                    NackMessage nack;
                    std::memcpy(&nack, pending_data.data() + sizeof(FrameHeader), sizeof(nack));
                    nacks_received_.fetch_add(1, std::memory_order_relaxed);

                    std::lock_guard<std::mutex> lock(pending_mutex_);
                    auto it = pending_acks_.find(nack.sequence_number);
                    if (it != pending_acks_.end()) {
                        try {
                            it->second.set_value(false);
                        } catch (...) {}
                        pending_acks_.erase(it);
                    }
                    break;
                }
                case WalMessageType::HEARTBEAT_ACK:
                    // Just ignore, heartbeat succeeded
                    break;
                default:
                    break;
            }

            pending_data.erase(pending_data.begin(), pending_data.begin() + static_cast<long>(frame_size));
        }
    }
}

} // namespace wal
