#include "network/socket.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <charconv>
#include <cstring>
#include <memory>

namespace minigolf::network {
namespace {

#ifdef _WIN32
using Handle = SOCKET;
using Length = int;
constexpr int kSendFlags = 0;

void startSockets() {
    static const int result = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data);
    }();
    if (result != 0) {
        throw NetworkError("The network of the system does not start");
    }
}

bool wouldBlock() {
    const int error = WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS;
}

void setNonBlocking(Handle handle) {
    u_long yes = 1;
    ioctlsocket(handle, FIONBIO, &yes);
}
#else
using Handle = int;
using Length = socklen_t;
constexpr int kSendFlags = MSG_NOSIGNAL;

void startSockets() {}

bool wouldBlock() {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR;
}

void setNonBlocking(Handle handle) {
    fcntl(handle, F_SETFL, fcntl(handle, F_GETFL, 0) | O_NONBLOCK);
    fcntl(handle, F_SETFD, FD_CLOEXEC);
}
#endif

Handle native(const Socket& socket) { return static_cast<Handle>(socket.handle()); }

Socket create(int family, int type, int protocol) {
    startSockets();
    const Handle handle = ::socket(family, type, protocol);
    Socket result(static_cast<std::intptr_t>(handle));
    if (result.open()) {
        setNonBlocking(handle);
    }
    return result;
}

void setOption(const Socket& socket, int level, int name, int value) {
    setsockopt(native(socket), level, name, reinterpret_cast<const char*>(&value), sizeof value);
}

// Messages are small and must not wait for each other.
void prepareStream(const Socket& socket) { setOption(socket, IPPROTO_TCP, TCP_NODELAY, 1); }

// Two games must not share a port, but one that was just left can be used.
void reservePort(const Socket& socket) {
#ifdef _WIN32
    setOption(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
    setOption(socket, SOL_SOCKET, SO_REUSEADDR, 1);
#endif
}

template <typename Address>
Endpoint endpointOf(const Address& address) {
    static_assert(sizeof(Address) <= sizeof(Endpoint::data));
    Endpoint result;
    std::memcpy(result.data.data(), &address, sizeof address);
    result.size = static_cast<int>(sizeof address);
    return result;
}

const sockaddr* native(const Endpoint& endpoint) {
    return reinterpret_cast<const sockaddr*>(endpoint.data.data());
}

sockaddr_in addressIn4(std::uint32_t address, std::uint16_t port) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_port = htons(port);
    result.sin_addr.s_addr = htonl(address);
    return result;
}

// Waits until a connection is made or refused.
bool finishConnection(const Socket& socket, std::chrono::steady_clock::time_point end,
                      const std::atomic<bool>& stop) {
    constexpr int kStep = 50'000;  // Microseconds.
    while (!stop && std::chrono::steady_clock::now() < end) {
        fd_set done;
        fd_set failed;
        FD_ZERO(&done);
        FD_ZERO(&failed);
        FD_SET(native(socket), &done);
        FD_SET(native(socket), &failed);
        timeval patience{0, kStep};
        const int count =
            select(static_cast<int>(socket.handle()) + 1, nullptr, &done, &failed, &patience);
        if (count > 0) {
            int error = 0;
            Length size = sizeof error;
            getsockopt(native(socket), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                       &size);
            return error == 0 && FD_ISSET(native(socket), &done);
        }
        if (count < 0 && !wouldBlock()) {
            return false;
        }
    }
    return false;
}

}  // namespace

void Socket::close() noexcept {
    if (open()) {
#ifdef _WIN32
        closesocket(static_cast<Handle>(handle_));
#else
        ::close(static_cast<Handle>(handle_));
#endif
        handle_ = kNone;
    }
}

std::string Endpoint::host() const {
    std::array<char, NI_MAXHOST> name{};
    if (getnameinfo(native(*this), static_cast<Length>(size), name.data(),
                    static_cast<Length>(name.size()), nullptr, 0, NI_NUMERICHOST) != 0) {
        return {};
    }
    return name.data();
}

Socket listenOn(std::uint16_t port) {
    constexpr int kWaiting = 8;
    if (Socket both = create(AF_INET6, SOCK_STREAM, IPPROTO_TCP); both.open()) {
        reservePort(both);
        setOption(both, IPPROTO_IPV6, IPV6_V6ONLY, 0);
        sockaddr_in6 any{};
        any.sin6_family = AF_INET6;
        any.sin6_port = htons(port);
        if (bind(native(both), reinterpret_cast<const sockaddr*>(&any), sizeof any) == 0 &&
            listen(native(both), kWaiting) == 0) {
            return both;
        }
    }
    Socket socket = create(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket.open()) {
        reservePort(socket);
        const sockaddr_in any = addressIn4(INADDR_ANY, port);
        if (bind(native(socket), reinterpret_cast<const sockaddr*>(&any), sizeof any) == 0 &&
            listen(native(socket), kWaiting) == 0) {
            return socket;
        }
    }
    throw NetworkError("Port " + std::to_string(port) + " cannot be used");
}

std::uint16_t portOf(const Socket& socket) {
    sockaddr_storage address{};
    Length size = sizeof address;
    if (getsockname(native(socket), reinterpret_cast<sockaddr*>(&address), &size) != 0) {
        return 0;
    }
    return ntohs(address.ss_family == AF_INET6
                     ? reinterpret_cast<const sockaddr_in6&>(address).sin6_port
                     : reinterpret_cast<const sockaddr_in&>(address).sin_port);
}

std::optional<Socket> accept(const Socket& listener) {
    const Handle handle = ::accept(native(listener), nullptr, nullptr);
    Socket socket(static_cast<std::intptr_t>(handle));
    if (!socket.open()) {
        return std::nullopt;
    }
    setNonBlocking(handle);
    prepareStream(socket);
    return socket;
}

Socket connectTo(const std::string& host, std::uint16_t port, std::chrono::milliseconds patience,
                 const std::atomic<bool>& stop) {
    startSockets();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) != 0) {
        return {};
    }
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> addresses(found, &freeaddrinfo);
    for (const addrinfo* address = found; address != nullptr && !stop;
         address = address->ai_next) {
        Socket socket = create(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (!socket.open()) {
            continue;
        }
        prepareStream(socket);
        const auto end = std::chrono::steady_clock::now() + patience;
        if (connect(native(socket), address->ai_addr, static_cast<Length>(address->ai_addrlen)) ==
                0 ||
            (wouldBlock() && finishConnection(socket, end, stop))) {
            return socket;
        }
    }
    return {};
}

bool receive(const Socket& socket, Bytes& buffer) {
    std::array<char, 4096> part;
    // Not everything at once if the other side sends without end.
    for (int count = 0; count < 16; ++count) {
        const auto size = recv(native(socket), part.data(), static_cast<int>(part.size()), 0);
        if (size == 0) {
            return false;
        }
        if (size < 0) {
            return wouldBlock();
        }
        buffer.insert(buffer.end(), part.data(), part.data() + size);
        if (static_cast<std::size_t>(size) < part.size()) {
            break;
        }
    }
    return true;
}

bool send(const Socket& socket, Bytes& buffer) {
    constexpr std::size_t kMost = 1 << 16;
    while (!buffer.empty()) {
        const auto size = ::send(native(socket), reinterpret_cast<const char*>(buffer.data()),
                                 static_cast<int>(std::min(buffer.size(), kMost)), kSendFlags);
        if (size < 0) {
            return wouldBlock();
        }
        buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(size));
    }
    return true;
}

void finishSending(const Socket& socket) {
#ifdef _WIN32
    shutdown(native(socket), SD_SEND);
#else
    shutdown(native(socket), SHUT_WR);
#endif
}

void waitForInput(const std::vector<const Socket*>& sockets, std::chrono::milliseconds patience) {
    std::vector<pollfd> waited;
    for (const Socket* socket : sockets) {
        waited.push_back({native(*socket), POLLIN, 0});
    }
    const auto time = static_cast<int>(patience.count());
#ifdef _WIN32
    WSAPoll(waited.data(), static_cast<ULONG>(waited.size()), time);
#else
    poll(waited.data(), static_cast<nfds_t>(waited.size()), time);
#endif
}

Socket openDatagrams(std::uint16_t port) {
    Socket socket = create(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    const sockaddr_in any = addressIn4(INADDR_ANY, port);
    if (!socket.open() ||
        bind(native(socket), reinterpret_cast<const sockaddr*>(&any), sizeof any) != 0) {
        throw NetworkError("Datagrams cannot be received at port " + std::to_string(port));
    }
    setOption(socket, SOL_SOCKET, SO_BROADCAST, 1);
    return socket;
}

void sendDatagram(const Socket& socket, const Endpoint& to, std::span<const std::uint8_t> bytes) {
    // One that is lost is sent again later.
    [[maybe_unused]] const auto sent =
        sendto(native(socket), reinterpret_cast<const char*>(bytes.data()),
               static_cast<int>(bytes.size()), kSendFlags, native(to),
               static_cast<Length>(to.size));
}

std::optional<Datagram> receiveDatagram(const Socket& socket) {
    std::array<char, 1024> part;
    // Windows also tells here that nobody received an earlier datagram.
    for (int count = 0; count < 16; ++count) {
        Datagram result;
        Length size = static_cast<Length>(result.from.data.size());
        const auto received = recvfrom(native(socket), part.data(), static_cast<int>(part.size()), 0,
                                       reinterpret_cast<sockaddr*>(result.from.data.data()), &size);
        if (received >= 0) {
            result.from.size = static_cast<int>(size);
            result.bytes.assign(part.data(), part.data() + received);
            return result;
        }
        if (wouldBlock()) {
            break;
        }
    }
    return std::nullopt;
}

std::vector<LocalNetwork> localNetworks(std::uint16_t port) {
    std::vector<LocalNetwork> networks;
    const auto add = [&](const sockaddr_in& own, const sockaddr_in& mask) {
        const std::uint32_t address = ntohl(own.sin_addr.s_addr);
        LocalNetwork network;
        network.address = endpointOf(own).host();
        network.broadcast =
            endpointOf(addressIn4(address | ~ntohl(mask.sin_addr.s_addr), port));
        networks.push_back(std::move(network));
    };
#ifdef _WIN32
    const Socket socket = create(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    std::array<INTERFACE_INFO, 32> interfaces{};
    DWORD size = 0;
    if (!socket.open() ||
        WSAIoctl(native(socket), SIO_GET_INTERFACE_LIST, nullptr, 0, interfaces.data(),
                 static_cast<DWORD>(sizeof interfaces), &size, nullptr, nullptr) != 0) {
        return networks;
    }
    for (std::size_t index = 0; index < size / sizeof(INTERFACE_INFO); ++index) {
        const INTERFACE_INFO& one = interfaces[index];
        if ((one.iiFlags & IFF_UP) != 0 && (one.iiFlags & IFF_LOOPBACK) == 0 &&
            one.iiAddress.Address.sa_family == AF_INET) {
            add(one.iiAddress.AddressIn, one.iiNetmask.AddressIn);
        }
    }
#else
    ifaddrs* first = nullptr;
    if (getifaddrs(&first) != 0) {
        return networks;
    }
    for (const ifaddrs* one = first; one != nullptr; one = one->ifa_next) {
        if (one->ifa_addr != nullptr && one->ifa_netmask != nullptr &&
            one->ifa_addr->sa_family == AF_INET && (one->ifa_flags & IFF_UP) != 0 &&
            (one->ifa_flags & IFF_LOOPBACK) == 0) {
            add(*reinterpret_cast<const sockaddr_in*>(one->ifa_addr),
                *reinterpret_cast<const sockaddr_in*>(one->ifa_netmask));
        }
    }
    freeifaddrs(first);
#endif
    // Those that the computer gave itself, without a network, come last.
    std::stable_partition(networks.begin(), networks.end(), [](const LocalNetwork& network) {
        return !network.address.starts_with("169.254.");
    });
    return networks;
}

Endpoint loopback(std::uint16_t port) { return endpointOf(addressIn4(INADDR_LOOPBACK, port)); }

std::optional<HostPort> parseAddress(const std::string& text, std::uint16_t usualPort) {
    const std::size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos) {
        return std::nullopt;
    }
    std::string host = text.substr(first, text.find_last_not_of(' ') - first + 1);
    std::string port;
    if (host.front() == '[') {
        const std::size_t end = host.find(']');
        if (end == std::string::npos || (end + 1 < host.size() && host[end + 1] != ':')) {
            return std::nullopt;
        }
        port = end + 1 < host.size() ? host.substr(end + 1) : "";
        host = host.substr(1, end - 1);
    } else if (std::count(host.begin(), host.end(), ':') == 1) {
        port = host.substr(host.find(':'));
        host.resize(host.find(':'));
    }
    if (host.empty() || host.find(' ') != std::string::npos) {
        return std::nullopt;
    }
    HostPort result{std::move(host), usualPort};
    if (!port.empty()) {
        const char* const end = port.data() + port.size();
        const auto [stop, error] = std::from_chars(port.data() + 1, end, result.port);
        if (error != std::errc{} || stop != end || result.port == 0) {
            return std::nullopt;
        }
    }
    return result;
}

}  // namespace minigolf::network
