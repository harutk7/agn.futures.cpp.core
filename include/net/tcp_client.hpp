#pragma once

#include <cstdint>
#include <string>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <optional>
#include <vector>
#include "socket_utils.hpp"

namespace net {

class TcpClient {
public:
    using DataHandler = std::function<void(const uint8_t* data, size_t size)>;
    using ConnectionCallback = std::function<void()>;
    using DisconnectionCallback = std::function<void()>;

    TcpClient(const std::string& host, uint16_t port);
    virtual ~TcpClient();

    // Non-copyable
    TcpClient(const TcpClient&) = delete;
    TcpClient& operator=(const TcpClient&) = delete;

    // Connection management
    [[nodiscard]] bool connect();
    void disconnect();
    [[nodiscard]] bool is_connected() const noexcept { return connected_.load(); }

    // I/O operations
    [[nodiscard]] bool send(const void* data, size_t size);
    [[nodiscard]] bool send(const std::vector<uint8_t>& data);
    [[nodiscard]] ssize_t receive(void* buffer, size_t size);
    [[nodiscard]] ssize_t receive_with_timeout(void* buffer, size_t size, int timeout_ms);

    // Async receive (starts background thread)
    void start_async_receive(DataHandler handler);
    void stop_async_receive();

    // Configuration
    void set_timeout_ms(uint32_t timeout) noexcept { timeout_ms_ = timeout; }
    void set_auto_reconnect(bool enable) noexcept { auto_reconnect_ = enable; }
    void set_connection_callback(ConnectionCallback cb) { on_connect_ = std::move(cb); }
    void set_disconnection_callback(DisconnectionCallback cb) { on_disconnect_ = std::move(cb); }

    // Getters
    [[nodiscard]] const std::string& get_host() const noexcept { return host_; }
    [[nodiscard]] uint16_t get_port() const noexcept { return port_; }
    [[nodiscard]] int get_socket() const noexcept { return socket_; }

protected:
    virtual void on_connected();
    virtual void on_disconnected();

private:
    void receive_loop();
    void reconnect_loop();

    std::string host_;
    uint16_t port_;
    int socket_{-1};
    std::atomic<bool> connected_{false};
    std::atomic<bool> should_stop_{false};
    std::atomic<bool> auto_reconnect_{false};

    std::thread receive_thread_;
    std::thread reconnect_thread_;
    std::mutex socket_mutex_;

    uint32_t timeout_ms_{5000};
    DataHandler data_handler_;
    ConnectionCallback on_connect_;
    DisconnectionCallback on_disconnect_;
};

} // namespace net
