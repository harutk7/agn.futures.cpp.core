#include "net/tcp_server.hpp"
#include <iostream>
#include <cstring>

namespace net {

TcpServer::TcpServer(uint16_t port)
    : port_(port)
{
}

TcpServer::~TcpServer() {
    stop();
}

bool TcpServer::start() {
    if (running_.load()) {
        return true;
    }

    // Create socket
    server_socket_ = SocketUtils::create_tcp_socket();
    if (server_socket_ < 0) {
        std::cerr << "Failed to create server socket\n";
        return false;
    }

    // Set socket options - SO_REUSEADDR allows reuse in TIME_WAIT
    if (!SocketUtils::set_reuse_addr(server_socket_, true)) {
        std::cerr << "Warning: Failed to set SO_REUSEADDR\n";
    }
    SocketUtils::set_tcp_nodelay(server_socket_, true);

    // Also try SO_REUSEPORT for quick rebind
    int reuseport = 1;
    setsockopt(server_socket_, SOL_SOCKET, SO_REUSEPORT, &reuseport, sizeof(reuseport));

    // Bind
    if (!SocketUtils::bind_socket(server_socket_, port_)) {
        std::cerr << "Failed to bind to port " << port_ << " (errno: " << errno << ")\n";
        SocketUtils::close_socket(server_socket_);
        server_socket_ = -1;
        return false;
    }

    // Listen
    if (!SocketUtils::listen_socket(server_socket_, 128)) {
        std::cerr << "Failed to listen on socket\n";
        SocketUtils::close_socket(server_socket_);
        server_socket_ = -1;
        return false;
    }

    should_stop_.store(false);
    running_.store(true);

    // Start accept thread
    accept_thread_ = std::thread(&TcpServer::accept_loop, this);

    return true;
}

void TcpServer::stop() {
    if (!running_.load()) {
        return;
    }

    should_stop_.store(true);
    running_.store(false);

    // Close server socket to interrupt accept()
    if (server_socket_ >= 0) {
        SocketUtils::close_socket(server_socket_);
        server_socket_ = -1;
    }

    // Wait for accept thread
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }

    // Wait for client threads
    {
        std::lock_guard<std::mutex> lock(threads_mutex_);
        client_threads_.clear();  // jthread destructor will join
    }
}

void TcpServer::accept_loop() {
    while (!should_stop_.load()) {
        sockaddr_in client_addr{};
        int client_socket = SocketUtils::accept_connection(server_socket_, client_addr);

        if (client_socket < 0) {
            if (should_stop_.load()) {
                break;
            }
            continue;
        }

        // Set client socket options
        SocketUtils::set_tcp_nodelay(client_socket, true);
        SocketUtils::set_keepalive(client_socket, true);

        int client_id = next_client_id_.fetch_add(1);
        std::string peer_addr = SocketUtils::get_peer_address(client_socket);

        // Start client handler thread
        {
            std::lock_guard<std::mutex> lock(threads_mutex_);
            client_threads_.emplace_back(
                &TcpServer::client_thread_func, this, client_socket, client_id, peer_addr
            );
        }
    }
}

void TcpServer::client_thread_func(int client_socket, int client_id, const std::string& peer_addr) {
    connected_clients_.fetch_add(1);
    on_client_connected(client_socket, client_id, peer_addr);

    if (client_handler_) {
        client_handler_(client_socket, client_id);
    }

    SocketUtils::close_socket(client_socket);
    connected_clients_.fetch_sub(1);
    on_client_disconnected(client_id);
}

void TcpServer::on_client_connected(int /*client_socket*/, int client_id, const std::string& peer_addr) {
    if (on_connect_) {
        on_connect_(client_id, peer_addr);
    }
}

void TcpServer::on_client_disconnected(int client_id) {
    if (on_disconnect_) {
        on_disconnect_(client_id);
    }
}

} // namespace net
