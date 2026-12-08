#ifndef UDP_LISTENER_HPP
#define UDP_LISTENER_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
using SocketHandle = SOCKET;
#else
using SocketHandle = int;
#endif

namespace sat {

class UdpListener {
public:
    UdpListener();
    ~UdpListener();

    UdpListener(const UdpListener&) = delete;
    UdpListener& operator=(const UdpListener&) = delete;

    // Binds to UDP port with a 250 ms receive timeout for clean shutdown
    bool bind(uint16_t port, std::string& err_msg);

    // Returns >0 bytes read, 0 on timeout, -1 on socket error
    int recv_datagram(std::vector<uint8_t>& out, size_t max_bytes = 2048);

    void close();

private:
    SocketHandle sock_;
    bool         wsa_initialized_ = false;
};

}  // namespace sat

#endif  // UDP_LISTENER_HPP
