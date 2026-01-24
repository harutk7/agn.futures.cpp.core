#include "net/socket_utils.hpp"
#include <cstring>
#include <cerrno>
#include <stdexcept>

namespace net {

int SocketUtils::create_tcp_socket() {
    int sock = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        return -1;
    }
    return sock;
}

bool SocketUtils::set_tcp_nodelay(int socket, bool enable) {
    int flag = enable ? 1 : 0;
    return ::setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag)) == 0;
}

bool SocketUtils::set_reuse_addr(int socket, bool enable) {
    int flag = enable ? 1 : 0;
    return ::setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &flag, sizeof(flag)) == 0;
}

bool SocketUtils::set_nonblocking(int socket, bool enable) {
    int flags = ::fcntl(socket, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    if (enable) {
        flags |= O_NONBLOCK;
    } else {
        flags &= ~O_NONBLOCK;
    }
    return ::fcntl(socket, F_SETFL, flags) == 0;
}

bool SocketUtils::set_keepalive(int socket, bool enable) {
    int flag = enable ? 1 : 0;
    return ::setsockopt(socket, SOL_SOCKET, SO_KEEPALIVE, &flag, sizeof(flag)) == 0;
}

bool SocketUtils::set_receive_buffer(int socket, int size) {
    return ::setsockopt(socket, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size)) == 0;
}

bool SocketUtils::set_send_buffer(int socket, int size) {
    return ::setsockopt(socket, SOL_SOCKET, SO_SNDBUF, &size, sizeof(size)) == 0;
}

bool SocketUtils::bind_socket(int socket, uint16_t port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    return ::bind(socket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
}

bool SocketUtils::listen_socket(int socket, int backlog) {
    return ::listen(socket, backlog) == 0;
}

int SocketUtils::accept_connection(int server_socket, sockaddr_in& client_addr) {
    socklen_t addr_len = sizeof(client_addr);
    return ::accept(server_socket, reinterpret_cast<sockaddr*>(&client_addr), &addr_len);
}

bool SocketUtils::connect_to(int socket, const std::string& host, uint16_t port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) <= 0) {
        return false;
    }

    return ::connect(socket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
}

ssize_t SocketUtils::send_all(int socket, const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    size_t sent = 0;

    while (sent < size) {
        ssize_t result = ::send(socket, bytes + sent, size - sent, MSG_NOSIGNAL);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (result == 0) {
            break;
        }
        sent += static_cast<size_t>(result);
    }

    return static_cast<ssize_t>(sent);
}

ssize_t SocketUtils::recv_all(int socket, void* buffer, size_t size) {
    auto* bytes = static_cast<uint8_t*>(buffer);
    size_t received = 0;

    while (received < size) {
        ssize_t result = ::recv(socket, bytes + received, size - received, 0);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (result == 0) {
            // Connection closed
            break;
        }
        received += static_cast<size_t>(result);
    }

    return static_cast<ssize_t>(received);
}

ssize_t SocketUtils::recv_with_timeout(int socket, void* buffer, size_t size, int timeout_ms) {
    int poll_result = poll_read(socket, timeout_ms);
    if (poll_result <= 0) {
        return poll_result;  // 0 = timeout, -1 = error
    }
    return recv_all(socket, buffer, size);
}

void SocketUtils::close_socket(int socket) {
    if (socket >= 0) {
        ::close(socket);
    }
}

std::string SocketUtils::get_peer_address(int socket) {
    sockaddr_in addr{};
    socklen_t addr_len = sizeof(addr);

    if (::getpeername(socket, reinterpret_cast<sockaddr*>(&addr), &addr_len) < 0) {
        return "unknown";
    }

    char ip_str[INET_ADDRSTRLEN];
    if (::inet_ntop(AF_INET, &addr.sin_addr, ip_str, sizeof(ip_str)) == nullptr) {
        return "unknown";
    }

    return std::string(ip_str) + ":" + std::to_string(ntohs(addr.sin_port));
}

bool SocketUtils::is_socket_connected(int socket) {
    int error = 0;
    socklen_t len = sizeof(error);

    if (::getsockopt(socket, SOL_SOCKET, SO_ERROR, &error, &len) < 0) {
        return false;
    }

    return error == 0;
}

int SocketUtils::poll_read(int socket, int timeout_ms) {
    pollfd pfd{};
    pfd.fd = socket;
    pfd.events = POLLIN;

    return ::poll(&pfd, 1, timeout_ms);
}

int SocketUtils::poll_write(int socket, int timeout_ms) {
    pollfd pfd{};
    pfd.fd = socket;
    pfd.events = POLLOUT;

    return ::poll(&pfd, 1, timeout_ms);
}

} // namespace net
