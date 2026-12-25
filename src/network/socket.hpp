#pragma once
// Port addition: the sockets of the system, which never block.

#include "network/bytes.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace minigolf::network {

class NetworkError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Socket {
public:
    static constexpr std::intptr_t kNone = -1;

    Socket() = default;
    explicit Socket(std::intptr_t handle) noexcept : handle_(handle) {}
    ~Socket() { close(); }
    Socket(Socket&& other) noexcept : handle_(std::exchange(other.handle_, kNone)) {}
    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = std::exchange(other.handle_, kNone);
        }
        return *this;
    }

    bool open() const noexcept { return handle_ != kNone; }
    std::intptr_t handle() const noexcept { return handle_; }
    void close() noexcept;

private:
    std::intptr_t handle_ = kNone;
};

// The address of a computer and a port, as the system keeps them.
struct Endpoint {
    alignas(8) std::array<std::uint8_t, 128> data{};
    int size = 0;

    std::string host() const;  // In digits, without the port.
};

// Listens on a port for IPv6 and IPv4, or for IPv4 only; 0 lets the system
// choose. Throws NetworkError if the port is already used.
Socket listenOn(std::uint16_t port);
std::uint16_t portOf(const Socket& socket);
// A new connection, if there is one.
std::optional<Socket> accept(const Socket& listener);
// Tries the addresses of a computer one after the other. No socket if none
// answers in time, or once stop is true.
Socket connectTo(const std::string& host, std::uint16_t port, std::chrono::milliseconds patience,
                 const std::atomic<bool>& stop);

// Adds what has arrived to a buffer. False once the connection is lost.
bool receive(const Socket& socket, Bytes& buffer);
// Sends the start of a buffer and removes it. False once the connection is lost.
bool send(const Socket& socket, Bytes& buffer);
// Tells the other side that nothing more will be sent.
void finishSending(const Socket& socket);
// Waits until something can be read, or for the given time.
void waitForInput(const std::vector<const Socket*>& sockets, std::chrono::milliseconds patience);

// Datagrams, over IPv4.
Socket openDatagrams(std::uint16_t port);  // Throws NetworkError.
void sendDatagram(const Socket& socket, const Endpoint& to, std::span<const std::uint8_t> bytes);
struct Datagram {
    Endpoint from;
    Bytes bytes;
};
std::optional<Datagram> receiveDatagram(const Socket& socket);

// The networks that this computer is on.
struct LocalNetwork {
    std::string address;  // Of this computer.
    Endpoint broadcast;   // Reaches all its computers, at the given port.
};
std::vector<LocalNetwork> localNetworks(std::uint16_t port);
// The same for this computer only.
Endpoint loopback(std::uint16_t port);

// Cuts "host", "host:port", "[v6]:port" or a bare IPv6 address. Nothing if the
// text is not one of them.
struct HostPort {
    std::string host;
    std::uint16_t port;
};
std::optional<HostPort> parseAddress(const std::string& text, std::uint16_t usualPort);

}  // namespace minigolf::network
