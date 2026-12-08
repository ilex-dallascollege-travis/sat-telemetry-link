#include "udp_listener.hpp"

#include <cstring>

#ifdef _WIN32
#include <ws2tcpip.h>
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
constexpr SocketHandle kInvalidSocket = -1;
#endif

namespace sat {

UdpListener::UdpListener() : sock_(kInvalidSocket) {}

UdpListener::~UdpListener() {
    close();
}

bool UdpListener::bind(uint16_t port, std::string& err_msg) {
    close();

#ifdef _WIN32
    WSADATA wsa_data{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        err_msg = "WSAStartup failed";
        return false;
    }
    wsa_initialized_ = true;
#endif

    sock_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock_ == kInvalidSocket) {
        err_msg = "Failed to create UDP socket";
        close();
        return false;
    }

    int reuse = 1;
    ::setsockopt(sock_, SOL_SOCKET, SO_REUSEADDR,
                 reinterpret_cast<const char*>(&reuse), sizeof(reuse));

#ifdef _WIN32
    DWORD timeout_ms = 250;
    ::setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO,
                 reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
#else
    struct timeval tv{};
    tv.tv_sec  = 0;
    tv.tv_usec = 250000;
    ::setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(port);

    if (::bind(sock_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        err_msg = "Failed to bind UDP port " + std::to_string(port);
        close();
        return false;
    }

    return true;
}

int UdpListener::recv_datagram(std::vector<uint8_t>& out, size_t max_bytes) {
    if (sock_ == kInvalidSocket) {
        return -1;
    }

    out.resize(max_bytes);
    sockaddr_in sender{};
    socklen_t sender_len = sizeof(sender);

    const int n = static_cast<int>(::recvfrom(
        sock_,
        reinterpret_cast<char*>(out.data()),
        static_cast<int>(out.size()),
        0,
        reinterpret_cast<sockaddr*>(&sender),
        &sender_len));

    if (n > 0) {
        out.resize(static_cast<size_t>(n));
        return n;
    }

    out.clear();

#ifdef _WIN32
    const int err = WSAGetLastError();
    if (err == WSAETIMEDOUT) {
        return 0;
    }
#else
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
        return 0;
    }
#endif

    return -1;
}

void UdpListener::close() {
    if (sock_ != kInvalidSocket) {
#ifdef _WIN32
        ::closesocket(sock_);
#else
        ::close(sock_);
#endif
        sock_ = kInvalidSocket;
    }

#ifdef _WIN32
    if (wsa_initialized_) {
        WSACleanup();
        wsa_initialized_ = false;
    }
#endif
}

}  // namespace sat
