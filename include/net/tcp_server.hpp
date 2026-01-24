#pragma once

#include <cstdint>
#include <string>
#include <atomic>
#include <thread>
#include <vector>
#include <functional>
#include <memory>
#include <mutex>
#include "socket_utils.hpp"

namespace net {

class TcpServer {
public:
    using ClientHandler = std::function<void(int client_socket, int client_id)>;
    using ConnectionCallback = std::function<void(int client_id, const std::string& peer_addr)>;
    using DisconnectionCallback = std::function<void(int client_id)>;

    explicit TcpServer(uint16_t port);
    virtual ~TcpServer();

    // Non-copyable
    TcpServer(const TcpServer&) = delete;
    TcpServer& operator=(const TcpServer&) = delete;

    // Server lifecycle
    [[nodiscard]] bool start();
    void stop();
    [[nodiscard]] bool is_running() const noexcept { return running_.load(); }

    // Configuration
    void set_client_handler(ClientHandler handler) { client_handler_ = std::move(handler); }
    void set_connection_callback(ConnectionCallback cb) { on_connect_ = std::move(cb); }
    void set_disconnection_callback(DisconnectionCallback cb) { on_disconnect_ = std::move(cb); }

    // Statistics
    [[nodiscard]] size_t get_connected_clients() const noexcept { return connected_clients_.load(); }
    [[nodiscard]] uint16_t get_port() const noexcept { return port_; }

protected:
    virtual void on_client_connected(int client_socket, int client_id, const std::string& peer_addr);
    virtual void on_client_disconnected(int client_id);

private:
    void accept_loop();
    void client_thread_func(int client_socket, int client_id, const std::string& peer_addr);

    uint16_t port_;
    int server_socket_{-1};
    std::atomic<bool> running_{false};
    std::atomic<bool> should_stop_{false};
    std::thread accept_thread_;
    std::vector<std::jthread> client_threads_;
    std::mutex threads_mutex_;
    std::atomic<size_t> connected_clients_{0};
    std::atomic<int> next_client_id_{0};

    ClientHandler client_handler_;
    ConnectionCallback on_connect_;
    DisconnectionCallback on_disconnect_;
};

} // namespace net
