#include "net.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "platform.hpp"
#include "util.hpp"

namespace net {

static constexpr int kPollSliceMs = 200;

int waitFd(int fd, short events, int timeoutMs, const std::atomic<bool>* cancel) {
    uint64_t deadline = timeoutMs >= 0 ? plat::nowMs() + uint64_t(timeoutMs) : 0;
    while (true) {
        if (cancel && cancel->load()) return -1;
        int slice = kPollSliceMs;
        if (timeoutMs >= 0) {
            uint64_t now = plat::nowMs();
            if (now >= deadline) return 0;
            if (deadline - now < uint64_t(slice)) slice = int(deadline - now);
        }
        pollfd p{};
        p.fd = fd;
        p.events = events;
        int r = poll(&p, 1, slice);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r > 0) {
            if (p.revents & (POLLERR | POLLNVAL)) return -1;
            // A hangup still lets pending data be read.
            return 1;
        }
    }
}

bool setNonBlocking(int fd, bool enable) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    flags = enable ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl(fd, F_SETFL, flags) == 0;
}

void closeFd(int fd) {
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        ::close(fd);
    }
}

std::string peerIp(int fd) {
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    if (getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return "";
    return util::ipToString(addr.sin_addr.s_addr);
}

bool peerClosed(int fd) {
    pollfd p{};
    p.fd = fd;
    p.events = POLLIN;
    int r = poll(&p, 1, 0);
    if (r <= 0) return false;
    if (p.revents & (POLLERR | POLLNVAL)) return true;
    if (p.revents & (POLLIN | POLLHUP)) {
        char c;
        long n = recv(fd, &c, 1, MSG_PEEK);
        if (n == 0) return true;
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return true;
    }
    return false;
}

static int connectAddr(const sockaddr_in& addr, int timeoutMs, const std::atomic<bool>* cancel, std::string* error) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        if (error) *error = util::format("socket() failed: %s", strerror(errno));
        return -1;
    }
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    int nodelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    setNonBlocking(fd, true);
    int r = connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (r != 0 && errno != EINPROGRESS && errno != EWOULDBLOCK) {
        if (error) *error = util::format("connect failed: %s", strerror(errno));
        ::close(fd);
        return -1;
    }
    if (r != 0) {
        int w = waitFd(fd, POLLOUT, timeoutMs, cancel);
        int soErr = 0;
        socklen_t len = sizeof(soErr);
        if (w == 1) getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len);
        if (w != 1 || soErr != 0) {
            if (error) {
                if (w == 0) *error = "connection timed out";
                else if (w < 0 && cancel && cancel->load()) *error = "canceled";
                else *error = util::format("connect failed: %s", strerror(soErr ? soErr : errno));
            }
            ::close(fd);
            return -1;
        }
    }
    return fd;
}

int connectTcp(const std::string& ip, uint16_t port, int timeoutMs, const std::atomic<bool>* cancel, std::string* error) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (util::parseIpv4(ip, addr.sin_addr.s_addr)) return connectAddr(addr, timeoutMs, cancel, error);

    // Host names can resolve to several servers; one being unreachable shouldn't fail the connection.
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(ip.c_str(), nullptr, &hints, &found) != 0 || !found) {
        if (error) *error = "could not find " + ip;
        return -1;
    }
    int fd = -1;
    for (addrinfo* a = found; a && fd < 0; a = a->ai_next) {
        addr.sin_addr = reinterpret_cast<sockaddr_in*>(a->ai_addr)->sin_addr;
        fd = connectAddr(addr, timeoutMs, cancel, error);
        if (cancel && cancel->load()) break;
    }
    freeaddrinfo(found);
    if (fd >= 0 && error) error->clear();
    return fd;
}

long SocketStream::read(void* buf, size_t len) {
    if (fd_ < 0) return -1;
    while (true) {
        long n = recv(fd_, buf, len, 0);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        if (waitFd(fd_, POLLIN, timeoutMs_, cancel_) != 1) return -1;
    }
}

long SocketStream::writeSome(const void* buf, size_t len) {
    if (fd_ < 0) return -1;
    while (true) {
        long n = send(fd_, buf, len, 0);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        if (waitFd(fd_, POLLOUT, timeoutMs_, cancel_) != 1) return -1;
    }
}

bool SocketStream::writeAll(const void* buf, size_t len) {
    const char* p = static_cast<const char*>(buf);
    while (len > 0) {
        long n = writeSome(p, len);
        if (n <= 0) return false;
        p += n;
        len -= size_t(n);
    }
    return true;
}

void SocketStream::close() {
    if (fd_ >= 0) {
        closeFd(fd_);
        fd_ = -1;
    }
}

} // namespace net
