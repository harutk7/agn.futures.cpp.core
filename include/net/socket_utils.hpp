#pragma once

#include <cstdint>
#include <string>
#include <optional>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>

namespace net {

class SocketUtils {
public:
    // Create a TCP socket
    [[nodiscard]] static int create_tcp_socket();

    // Set socket options for performance
    static bool set_tcp_nodelay(int socket, bool enable = true);
    static bool set_reuse_addr(int socket, bool enable = true);
    static bool set_nonblocking(int socket, bool enable = true);
    static bool set_keepalive(int socket, bool enable = true);
    static bool set_receive_buffer(int socket, int size);
    static bool set_send_buffer(int socket, int size);

    // Connection helpers
    [[nodiscard]] static bool bind_socket(int socket, uint16_t port);
    [[nodiscard]] static bool listen_socket(int socket, int backlog = 128);
    [[nodiscard]] static int accept_connection(int server_socket, sockaddr_in& client_addr);
    [[nodiscard]] static bool connect_to(int socket, const std::string& host, uint16_t port);

    // I/O helpers
    [[nodiscard]] static ssize_t send_all(int socket, const void* data, size_t size);
    [[nodiscard]] static ssize_t recv_all(int socket, void* buffer, size_t size);
    [[nodiscard]] static ssize_t recv_with_timeout(int socket, void* buffer, size_t size, int timeout_ms);

    // Utility
    static void close_socket(int socket);
    [[nodiscard]] static std::string get_peer_address(int socket);
    [[nodiscard]] static bool is_socket_connected(int socket);

    // Poll wrapper
    [[nodiscard]] static int poll_read(int socket, int timeout_ms);
    [[nodiscard]] static int poll_write(int socket, int timeout_ms);
};

// RAII socket wrapper
class Socket {
public:
    Socket() : fd_(-1) {}
    explicit Socket(int fd) : fd_(fd) {}
    ~Socket() { close(); }

    // Non-copyable
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // Movable
    Socket(Socket&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) {
            close();
            fd_ = other.fd_;
            other.fd_ = -1;
        }
        return *this;
    }

    [[nodiscard]] int fd() const noexcept { return fd_; }
    [[nodiscard]] bool valid() const noexcept { return fd_ >= 0; }

    void close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    int release() noexcept {
        int fd = fd_;
        fd_ = -1;
        return fd;
    }

private:
    int fd_;
};

} // namespace net
