#include "matching/matching_engine.hpp"
#include "net/socket_utils.hpp"
#include "protocol/order_protocol.hpp"
#include <iostream>
#include <cstring>

namespace matching {

MatchingEngine::MatchingEngine(
    uint16_t port,
    const std::vector<WalServerConfig>& wal_servers
)
    : port_(port)
    , tcp_server_(std::make_unique<net::TcpServer>(port))
{
    // Create WAL clients
    for (const auto& config : wal_servers) {
        wal_clients_.push_back(std::make_unique<wal::WalTcpClient>(config.host, config.port, false));
    }

    // Set up client handler
    tcp_server_->set_client_handler([this](int socket, int client_id) {
        handle_client(socket, client_id);
    });

    tcp_server_->set_connection_callback([](int client_id, const std::string& peer_addr) {
        std::cout << "[Matching Engine] Client " << client_id << " connected from " << peer_addr << "\n";
    });

    tcp_server_->set_disconnection_callback([](int client_id) {
        std::cout << "[Matching Engine] Client " << client_id << " disconnected\n";
    });
}

MatchingEngine::~MatchingEngine() {
    stop();
}

bool MatchingEngine::start() {
    std::cout << "[Matching Engine] Starting on port " << port_ << "\n";

    // Connect to all WAL servers
    for (size_t i = 0; i < wal_clients_.size(); ++i) {
        if (!wal_clients_[i]->connect()) {
            std::cerr << "[Matching Engine] Failed to connect to WAL server " << i << "\n";
            return false;
        }
        std::cout << "[Matching Engine] Connected to WAL server " << i
                  << " (" << wal_clients_[i]->get_host() << ":" << wal_clients_[i]->get_port() << ")\n";
    }

    return tcp_server_->start();
}

void MatchingEngine::stop() {
    tcp_server_->stop();

    // Disconnect from WAL servers
    for (auto& client : wal_clients_) {
        client->disconnect();
    }

    std::cout << "[Matching Engine] Stopped\n";
}

bool MatchingEngine::is_running() const noexcept {
    return tcp_server_->is_running();
}

MatchingEngine::Stats MatchingEngine::get_stats() const noexcept {
    Stats stats;
    stats.orders_received = orders_received_.load(std::memory_order_acquire);
    stats.orders_sent_to_wal = orders_sent_to_wal_.load(std::memory_order_acquire);
    stats.orders_acked = orders_acked_.load(std::memory_order_acquire);
    stats.orders_failed = orders_failed_.load(std::memory_order_acquire);
    stats.total_bytes_sent = total_bytes_sent_.load(std::memory_order_acquire);
    stats.total_bytes_received = total_bytes_received_.load(std::memory_order_acquire);
    return stats;
}

void MatchingEngine::reset_stats() noexcept {
    orders_received_.store(0, std::memory_order_release);
    orders_sent_to_wal_.store(0, std::memory_order_release);
    orders_acked_.store(0, std::memory_order_release);
    orders_failed_.store(0, std::memory_order_release);
    total_bytes_sent_.store(0, std::memory_order_release);
    total_bytes_received_.store(0, std::memory_order_release);
}

bool MatchingEngine::submit_order(const wal::OrderWriteMessage& order) {
    orders_received_.fetch_add(1, std::memory_order_relaxed);
    return send_to_wal(order);
}

bool MatchingEngine::submit_batch(const std::vector<wal::OrderWriteMessage>& orders) {
    orders_received_.fetch_add(orders.size(), std::memory_order_relaxed);
    return send_batch_to_wal(orders);
}

void MatchingEngine::handle_client(int client_socket, [[maybe_unused]] int client_id) {
    std::vector<uint8_t> buffer(65536);
    std::vector<uint8_t> pending_data;

    while (tcp_server_->is_running()) {
        int poll_result = net::SocketUtils::poll_read(client_socket, 100);
        if (poll_result < 0) {
            break;
        }
        if (poll_result == 0) {
            continue;
        }

        ssize_t received = ::recv(client_socket, buffer.data(), buffer.size(), 0);
        if (received <= 0) {
            break;
        }

        total_bytes_received_.fetch_add(static_cast<uint64_t>(received), std::memory_order_relaxed);
        pending_data.insert(pending_data.end(), buffer.begin(), buffer.begin() + received);

        // Process complete order requests
        while (pending_data.size() >= sizeof(protocol::OrderRequest)) {
            protocol::OrderRequest req;
            std::memcpy(&req, pending_data.data(), sizeof(req));

            // Convert to WAL message
            static std::atomic<uint64_t> exchange_order_id{0};
            uint64_t oid = exchange_order_id.fetch_add(1, std::memory_order_relaxed);
            uint32_t seq = static_cast<uint32_t>(oid);

            wal::OrderWriteMessage wal_msg = protocol::to_wal_message(req, oid, seq);
            orders_received_.fetch_add(1, std::memory_order_relaxed);

            // Send to WAL
            bool success = send_to_wal(wal_msg);

            // Send response
            protocol::OrderResponse resp;
            resp.client_order_id = req.client_order_id;
            resp.exchange_order_id = oid;
            resp.status = success ? protocol::OrderResponseStatus::ACCEPTED : protocol::OrderResponseStatus::REJECTED;

            auto now = std::chrono::high_resolution_clock::now();
            resp.timestamp_ns = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());

            net::SocketUtils::send_all(client_socket, &resp, sizeof(resp));
            total_bytes_sent_.fetch_add(sizeof(resp), std::memory_order_relaxed);

            pending_data.erase(pending_data.begin(), pending_data.begin() + sizeof(protocol::OrderRequest));
        }
    }
}

bool MatchingEngine::send_to_wal(const wal::OrderWriteMessage& order) {
    if (wal_clients_.empty()) {
        return false;
    }

    size_t wal_idx = select_wal_server();
    auto& client = wal_clients_[wal_idx];

    orders_sent_to_wal_.fetch_add(1, std::memory_order_relaxed);

    bool success;
    if (wal_sync_mode_.load()) {
        success = client->write_order_sync(order);
    } else {
        success = client->write_order_fire_forget(order);
    }

    if (success) {
        orders_acked_.fetch_add(1, std::memory_order_relaxed);
    } else {
        orders_failed_.fetch_add(1, std::memory_order_relaxed);
    }

    return success;
}

bool MatchingEngine::send_batch_to_wal(const std::vector<wal::OrderWriteMessage>& orders) {
    if (wal_clients_.empty() || orders.empty()) {
        return false;
    }

    // Split orders across WAL servers
    size_t num_servers = wal_clients_.size();
    std::vector<std::vector<wal::OrderWriteMessage>> batches(num_servers);

    for (size_t i = 0; i < orders.size(); ++i) {
        size_t server_idx = i % num_servers;
        batches[server_idx].push_back(orders[i]);
    }

    bool all_success = true;

    for (size_t i = 0; i < num_servers; ++i) {
        if (batches[i].empty()) {
            continue;
        }

        orders_sent_to_wal_.fetch_add(batches[i].size(), std::memory_order_relaxed);

        bool success;
        if (wal_sync_mode_.load()) {
            success = wal_clients_[i]->write_batch_sync(batches[i]);
        } else {
            success = wal_clients_[i]->write_batch_fire_forget(batches[i]);
        }

        if (success) {
            orders_acked_.fetch_add(batches[i].size(), std::memory_order_relaxed);
        } else {
            orders_failed_.fetch_add(batches[i].size(), std::memory_order_relaxed);
            all_success = false;
        }
    }

    return all_success;
}

size_t MatchingEngine::select_wal_server() noexcept {
    if (wal_clients_.empty()) {
        return 0;
    }
    return next_wal_server_.fetch_add(1, std::memory_order_relaxed) % wal_clients_.size();
}

} // namespace matching
