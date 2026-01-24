#include "net/tcp_client.hpp"
#include <iostream>
#include <cstring>

namespace net {

TcpClient::TcpClient(const std::string& host, uint16_t port)
    : host_(host)
    , port_(port)
{
}

TcpClient::~TcpClient() {
    disconnect();
}

bool TcpClient::connect() {
    if (connected_.load()) {
        return true;
    }

    std::lock_guard<std::mutex> lock(socket_mutex_);

    // Create socket
    socket_ = SocketUtils::create_tcp_socket();
    if (socket_ < 0) {
        std::cerr << "Failed to create client socket\n";
        return false;
    }

    // Set socket options
    SocketUtils::set_tcp_nodelay(socket_, true);
    SocketUtils::set_keepalive(socket_, true);

    // Connect
    if (!SocketUtils::connect_to(socket_, host_, port_)) {
        std::cerr << "Failed to connect to " << host_ << ":" << port_ << "\n";
        SocketUtils::close_socket(socket_);
        socket_ = -1;
        return false;
    }

    connected_.store(true);
    should_stop_.store(false);
    on_connected();

    return true;
}

void TcpClient::disconnect() {
    should_stop_.store(true);

    // Stop async receive
    stop_async_receive();

    {
        std::lock_guard<std::mutex> lock(socket_mutex_);
        if (socket_ >= 0) {
            SocketUtils::close_socket(socket_);
            socket_ = -1;
        }
    }

    if (connected_.exchange(false)) {
        on_disconnected();
    }
}

bool TcpClient::send(const void* data, size_t size) {
    if (!connected_.load()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(socket_mutex_);
    ssize_t sent = SocketUtils::send_all(socket_, data, size);
    return sent == static_cast<ssize_t>(size);
}

bool TcpClient::send(const std::vector<uint8_t>& data) {
    return send(data.data(), data.size());
}

ssize_t TcpClient::receive(void* buffer, size_t size) {
    if (!connected_.load()) {
        return -1;
    }

    return SocketUtils::recv_all(socket_, buffer, size);
}

ssize_t TcpClient::receive_with_timeout(void* buffer, size_t size, int timeout_ms) {
    if (!connected_.load()) {
        return -1;
    }

    return SocketUtils::recv_with_timeout(socket_, buffer, size, timeout_ms);
}

void TcpClient::start_async_receive(DataHandler handler) {
    if (receive_thread_.joinable()) {
        return;  // Already running
    }

    data_handler_ = std::move(handler);
    receive_thread_ = std::thread(&TcpClient::receive_loop, this);
}

void TcpClient::stop_async_receive() {
    should_stop_.store(true);
    if (receive_thread_.joinable()) {
        receive_thread_.join();
    }
}

void TcpClient::receive_loop() {
    std::vector<uint8_t> buffer(65536);

    while (!should_stop_.load() && connected_.load()) {
        int poll_result = SocketUtils::poll_read(socket_, 100);
        if (poll_result < 0) {
            break;
        }
        if (poll_result == 0) {
            continue;  // Timeout, check should_stop
        }

        ssize_t received = ::recv(socket_, buffer.data(), buffer.size(), 0);
        if (received <= 0) {
            if (received == 0) {
                // Connection closed
                disconnect();
            }
            break;
        }

        if (data_handler_) {
            data_handler_(buffer.data(), static_cast<size_t>(received));
        }
    }
}

void TcpClient::reconnect_loop() {
    while (!should_stop_.load() && auto_reconnect_.load()) {
        if (!connected_.load()) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            connect();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void TcpClient::on_connected() {
    if (on_connect_) {
        on_connect_();
    }
}

void TcpClient::on_disconnected() {
    if (on_disconnect_) {
        on_disconnect_();
    }
}

} // namespace net
