#include "wal/wal_tcp_server.hpp"
#include "net/socket_utils.hpp"
#include <iostream>
#include <cstring>

namespace wal {

WalTcpServer::WalTcpServer(
    uint16_t port,
    size_t ring_buffer_capacity,
    bool enable_overwrite,
    int server_id
)
    : port_(port)
    , server_id_(server_id)
    , ring_buffer_(std::make_unique<RingBuffer>(RingBufferConfig{
        .capacity_bytes = ring_buffer_capacity,
        .enable_overwrite = enable_overwrite
    }))
    , tcp_server_(std::make_unique<net::TcpServer>(port))
{
    // Set up client handler
    tcp_server_->set_client_handler([this](int socket, int client_id) {
        handle_client(socket, client_id);
    });

    tcp_server_->set_connection_callback([this](int client_id, const std::string& peer_addr) {
        std::cout << "[WAL Server " << server_id_ << "] Client " << client_id
                  << " connected from " << peer_addr << "\n";
    });

    tcp_server_->set_disconnection_callback([this](int client_id) {
        std::cout << "[WAL Server " << server_id_ << "] Client " << client_id << " disconnected\n";
    });
}

WalTcpServer::~WalTcpServer() {
    stop();
}

bool WalTcpServer::start() {
    std::cout << "[WAL Server " << server_id_ << "] Starting on port " << port_ << "\n";
    return tcp_server_->start();
}

void WalTcpServer::stop() {
    tcp_server_->stop();
    std::cout << "[WAL Server " << server_id_ << "] Stopped\n";
}

bool WalTcpServer::is_running() const noexcept {
    return tcp_server_->is_running();
}

size_t WalTcpServer::get_connected_clients() const noexcept {
    return tcp_server_->get_connected_clients();
}

RingBuffer::Stats WalTcpServer::get_ring_stats() const noexcept {
    return ring_buffer_->get_stats();
}

WalTcpServer::ServerStats WalTcpServer::get_server_stats() const noexcept {
    ServerStats stats;
    stats.orders_received = orders_received_.load(std::memory_order_acquire);
    stats.batches_received = batches_received_.load(std::memory_order_acquire);
    stats.heartbeats_received = heartbeats_received_.load(std::memory_order_acquire);
    stats.acks_sent = acks_sent_.load(std::memory_order_acquire);
    stats.nacks_sent = nacks_sent_.load(std::memory_order_acquire);
    return stats;
}

void WalTcpServer::handle_client(int client_socket, int client_id) {
    std::vector<uint8_t> buffer(65536);
    std::vector<uint8_t> pending_data;

    while (tcp_server_->is_running()) {
        // Poll with timeout
        int poll_result = net::SocketUtils::poll_read(client_socket, 100);
        if (poll_result < 0) {
            break;  // Error
        }
        if (poll_result == 0) {
            continue;  // Timeout, check running flag
        }

        // Receive data
        ssize_t received = ::recv(client_socket, buffer.data(), buffer.size(), 0);
        if (received <= 0) {
            break;  // Connection closed or error
        }

        // Append to pending data
        pending_data.insert(pending_data.end(), buffer.begin(), buffer.begin() + received);

        // Process complete frames
        while (pending_data.size() >= sizeof(FrameHeader)) {
            // Parse header
            auto header_opt = WalProtocol::parse_header(std::span<const uint8_t>(pending_data));
            if (!header_opt) {
                // Invalid header, skip byte
                pending_data.erase(pending_data.begin());
                continue;
            }

            const auto& header = *header_opt;
            size_t frame_size = WalProtocol::get_frame_size(header);

            if (pending_data.size() < frame_size) {
                break;  // Need more data
            }

            // Validate CRC
            uint32_t received_crc;
            std::memcpy(&received_crc, pending_data.data() + sizeof(FrameHeader) + header.length, sizeof(uint32_t));

            if (!WalProtocol::validate_crc(pending_data.data(), sizeof(FrameHeader) + header.length, received_crc)) {
                send_nack(client_socket, header.sequence, WalErrorCode::CHECKSUM_MISMATCH, "CRC mismatch");
                pending_data.erase(pending_data.begin(), pending_data.begin() + static_cast<long>(frame_size));
                continue;
            }

            // Handle message
            handle_message(client_socket, client_id, pending_data.data(), frame_size);

            // Remove processed frame
            pending_data.erase(pending_data.begin(), pending_data.begin() + static_cast<long>(frame_size));
        }
    }
}

void WalTcpServer::handle_message(int client_socket, int client_id, const uint8_t* data, size_t size) {
    if (size < sizeof(FrameHeader)) {
        return;
    }

    FrameHeader header;
    std::memcpy(&header, data, sizeof(header));

    const uint8_t* payload = data + sizeof(FrameHeader);
    [[maybe_unused]] size_t payload_size = header.length;

    switch (header.type) {
        case WalMessageType::ORDER_WRITE: {
            if (header.length >= sizeof(OrderWriteMessage)) {
                OrderWriteMessage msg;
                std::memcpy(&msg, payload, sizeof(msg));
                handle_order_write(client_socket, client_id, msg, header.sequence);
            }
            break;
        }
        case WalMessageType::BATCH_WRITE: {
            if (header.length >= sizeof(BatchWriteHeader)) {
                BatchWriteHeader batch_header;
                std::memcpy(&batch_header, payload, sizeof(batch_header));
                const uint8_t* orders_data = payload + sizeof(BatchWriteHeader);
                size_t orders_size = header.length - sizeof(BatchWriteHeader);
                handle_batch_write(client_socket, client_id, batch_header, orders_data, orders_size, header.sequence);
            }
            break;
        }
        case WalMessageType::HEARTBEAT: {
            handle_heartbeat(client_socket, header.sequence);
            break;
        }
        case WalMessageType::STATS_REQUEST: {
            handle_stats_request(client_socket, header.sequence);
            break;
        }
        default:
            send_nack(client_socket, header.sequence, WalErrorCode::INVALID_MESSAGE, "Unknown message type");
            break;
    }
}

void WalTcpServer::handle_order_write(int client_socket, int client_id, const OrderWriteMessage& msg, uint32_t sequence) {
    // Write to ring buffer
    bool success = ring_buffer_->write(reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));

    if (success) {
        orders_received_.fetch_add(1, std::memory_order_relaxed);

        // Call write callback if set
        if (write_callback_) {
            write_callback_(msg, client_id);
        }

        // Send ACK
        uint64_t ring_pos = ring_buffer_->get_write_position();
        uint64_t bytes_avail = ring_buffer_->free_bytes();
        send_ack(client_socket, sequence, ring_pos, bytes_avail);
    } else {
        send_nack(client_socket, sequence, WalErrorCode::BUFFER_FULL, "Ring buffer full");
    }
}

void WalTcpServer::handle_batch_write(
    int client_socket,
    int client_id,
    const BatchWriteHeader& header,
    const uint8_t* orders_data,
    size_t orders_size,
    uint32_t sequence
) {
    size_t expected_size = header.order_count * sizeof(OrderWriteMessage);
    if (orders_size < expected_size) {
        send_nack(client_socket, sequence, WalErrorCode::INVALID_MESSAGE, "Batch size mismatch");
        return;
    }

    // Write all orders to ring buffer
    bool success = ring_buffer_->write(orders_data, expected_size);

    if (success) {
        orders_received_.fetch_add(header.order_count, std::memory_order_relaxed);
        batches_received_.fetch_add(1, std::memory_order_relaxed);

        // Call write callback for each order if set
        if (write_callback_) {
            const auto* orders = reinterpret_cast<const OrderWriteMessage*>(orders_data);
            for (uint16_t i = 0; i < header.order_count; ++i) {
                write_callback_(orders[i], client_id);
            }
        }

        // Send ACK
        uint64_t ring_pos = ring_buffer_->get_write_position();
        uint64_t bytes_avail = ring_buffer_->free_bytes();
        send_ack(client_socket, sequence, ring_pos, bytes_avail);
    } else {
        send_nack(client_socket, sequence, WalErrorCode::BUFFER_FULL, "Ring buffer full");
    }
}

void WalTcpServer::handle_heartbeat(int client_socket, uint32_t sequence) {
    heartbeats_received_.fetch_add(1, std::memory_order_relaxed);
    send_heartbeat_ack(client_socket, sequence);
}

void WalTcpServer::handle_stats_request(int client_socket, uint32_t sequence) {
    send_stats_response(client_socket, sequence);
}

void WalTcpServer::send_ack(int client_socket, uint32_t sequence, uint64_t ring_pos, uint64_t bytes_avail) {
    AckMessage ack;
    ack.sequence_number = sequence;
    ack.status = 0;  // Success
    ack.ring_position = ring_pos;
    ack.bytes_available = bytes_avail;

    auto frame = WalProtocol::serialize(WalMessageType::ACK, sequence, ack);

    std::lock_guard<std::mutex> lock(send_mutex_);
    net::SocketUtils::send_all(client_socket, frame.data(), frame.size());
    acks_sent_.fetch_add(1, std::memory_order_relaxed);
}

void WalTcpServer::send_nack(int client_socket, uint32_t sequence, WalErrorCode error_code, const char* error_msg) {
    NackMessage nack;
    nack.sequence_number = sequence;
    nack.error_code = error_code;
    std::strncpy(nack.error_message, error_msg, sizeof(nack.error_message) - 1);
    nack.error_message[sizeof(nack.error_message) - 1] = '\0';

    auto frame = WalProtocol::serialize(WalMessageType::NACK, sequence, nack);

    std::lock_guard<std::mutex> lock(send_mutex_);
    net::SocketUtils::send_all(client_socket, frame.data(), frame.size());
    nacks_sent_.fetch_add(1, std::memory_order_relaxed);
}

void WalTcpServer::send_stats_response(int client_socket, uint32_t sequence) {
    auto ring_stats = ring_buffer_->get_stats();

    StatsResponseMessage stats;
    stats.total_orders = ring_stats.write_count;
    stats.total_bytes_written = ring_stats.bytes_written;
    stats.bytes_available = ring_buffer_->free_bytes();
    stats.overwrite_count = ring_stats.overwrite_count;
    stats.ring_capacity = ring_buffer_->capacity();

    auto frame = WalProtocol::serialize(WalMessageType::STATS_RESPONSE, sequence, stats);

    std::lock_guard<std::mutex> lock(send_mutex_);
    net::SocketUtils::send_all(client_socket, frame.data(), frame.size());
}

void WalTcpServer::send_heartbeat_ack(int client_socket, uint32_t sequence) {
    auto now = std::chrono::high_resolution_clock::now();
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();

    HeartbeatMessage hb;
    hb.timestamp_ns = static_cast<uint64_t>(ns);

    auto frame = WalProtocol::serialize(WalMessageType::HEARTBEAT_ACK, sequence, hb);

    std::lock_guard<std::mutex> lock(send_mutex_);
    net::SocketUtils::send_all(client_socket, frame.data(), frame.size());
}

} // namespace wal
