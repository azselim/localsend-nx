#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "core.hpp"
#include "http.hpp"
#include "json.hpp"
#include "net.hpp"
#include "util.hpp"

namespace ls {

void Core::scheduleAnnouncements() {
    // A single datagram is easily lost, so announcements go out as a short burst.
    uint64_t now = plat::nowMs();
    std::lock_guard<std::mutex> lock(mutex_);
    announceAt_.push_back(now + 100);
    announceAt_.push_back(now + 600);
    announceAt_.push_back(now + 2500);
}

int Core::openMulticastSocket(uint32_t localIp, uint16_t port, const std::string& group, std::string* error) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        if (error) *error = util::format("socket() failed: %s", strerror(errno));
        return -1;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (error) *error = util::format("UDP port %u unavailable: %s", unsigned(port), strerror(errno));
        ::close(fd);
        return -1;
    }
    ip_mreq mreq{};
    util::parseIpv4(group, mreq.imr_multiaddr.s_addr);
    mreq.imr_interface.s_addr = localIp;
    if (setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) != 0) {
        if (error) *error = util::format("joining multicast group failed: %s", strerror(errno));
        ::close(fd);
        return -1;
    }
    in_addr iface{};
    iface.s_addr = localIp;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &iface, sizeof(iface));
    unsigned char ttl = 1;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    net::setNonBlocking(fd, true);
    return fd;
}

void Core::sendMulticast(int sock, uint16_t port, const std::string& group, bool announce) {
    std::string payload = self().toJson(DeviceInfo::Shape::Multicast, announce).dump();
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    util::parseIpv4(group, to.sin_addr.s_addr);
    sendto(sock, payload.data(), payload.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
}

void Core::handleDatagram(const char* data, size_t len, const std::string& fromIp) {
    json::Value v;
    DeviceInfo info;
    if (!json::parse(std::string(data, len), v) || !DeviceInfo::fromJson(v, info)) return;
    if (info.fingerprint == self().fingerprint) return;
    bool announce = v["announce"].asBool(false) || v["announcement"].asBool(false);
    addDevice(info, fromIp);
    if (announce && settings().discoverable) {
        RegisterJob job;
        job.ip = fromIp;
        job.port = info.port;
        job.https = info.https;
        job.fingerprint = info.fingerprint;
        job.fromAnnouncement = true;
        queueRegister(job);
    }
}

void Core::queueRegister(const RegisterJob& job) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& j : registerJobs_) {
        if (j.ip == job.ip && j.port == job.port) return;
    }
    if (registerJobs_.size() < 512) registerJobs_.push_back(job);
}

void Core::discoveryLoop() {
    int sock = -1;
    uint32_t boundIp = 0;
    uint16_t boundPort = 0;
    std::string boundGroup;
    uint64_t lastCheck = 0;
    std::vector<char> buf(65536);

    while (!stop_) {
        uint64_t now = plat::nowMs();
        bool rebind;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            rebind = rebindDiscovery_;
            rebindDiscovery_ = false;
        }
        if (rebind || sock < 0 || now - lastCheck > 2000) {
            lastCheck = now;
            uint32_t ip = 0, mask = 0;
            bool online = plat::localIpv4(ip, mask);
            Settings st = settings();
            uint16_t port = st.port;
            std::string group = st.multicastGroup;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                localIp_ = online ? util::ipToString(ip) : "";
            }
            if (!online) {
                if (sock >= 0) ::close(sock);
                sock = -1;
                std::lock_guard<std::mutex> lock(mutex_);
                multicastOk_ = false;
                multicastError_ = "Not connected to a network";
            } else if (rebind || sock < 0 || ip != boundIp || port != boundPort || group != boundGroup) {
                if (sock >= 0) ::close(sock);
                std::string error;
                sock = openMulticastSocket(ip, port, group, &error);
                boundIp = ip;
                boundPort = port;
                boundGroup = group;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    multicastOk_ = sock >= 0;
                    multicastError_ = error;
                }
                if (sock >= 0) {
                    log("Multicast discovery active on %s:%u (group %s)", util::ipToString(ip).c_str(), unsigned(port), group.c_str());
                    scheduleAnnouncements();
                } else {
                    log("Multicast unavailable: %s", error.c_str());
                }
            }
        }
        if (sock < 0) {
            plat::sleepMs(500);
            continue;
        }

        int dueAnnouncements = 0;
        bool reply = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (size_t i = 0; i < announceAt_.size();) {
                if (announceAt_[i] <= now) {
                    dueAnnouncements++;
                    announceAt_.erase(announceAt_.begin() + long(i));
                } else {
                    i++;
                }
            }
            reply = udpReplyPending_;
            udpReplyPending_ = false;
        }
        // A hidden device only listens.
        bool discoverable = settings().discoverable;
        if (dueAnnouncements > 0 && discoverable) sendMulticast(sock, boundPort, boundGroup, true);
        if (reply && discoverable) sendMulticast(sock, boundPort, boundGroup, false);

        if (net::waitFd(sock, POLLIN, 100, &stop_) != 1) continue;
        while (true) {
            sockaddr_in from{};
            socklen_t fromLen = sizeof(from);
            long n = recvfrom(sock, buf.data(), buf.size(), 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n <= 0) break;
            handleDatagram(buf.data(), size_t(n), util::ipToString(from.sin_addr.s_addr));
        }
    }
    if (sock >= 0) ::close(sock);
}

void Core::registerLoop() {
    while (!stop_) {
        RegisterJob job;
        bool have = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!registerJobs_.empty()) {
                job = registerJobs_.front();
                registerJobs_.pop_front();
                have = true;
            }
        }
        if (!have) {
            plat::sleepMs(50);
            continue;
        }

        DeviceInfo me = self();
        std::string body = me.toJson(DeviceInfo::Shape::Register).dump();
        // Registering tells the other device about this one; a hidden device only asks for its info.
        bool hidden = !settings().discoverable;
        bool ok = false;
        for (int attempt = 0; attempt < (job.tryBoth ? 2 : 1) && !ok && !stop_; attempt++) {
            bool https = job.tryBoth ? attempt == 0 : job.https;
            http::ClientRequest req;
            req.https = https;
            req.host = job.ip;
            req.port = job.port;
            if (hidden) {
                req.method = "GET";
                req.target = std::string(kApiInfo) + http::buildQuery({{"fingerprint", me.fingerprint}});
            } else {
                req.target = kApiRegister;
                req.body = body;
                req.contentType = "application/json";
            }
            req.connectTimeoutMs = 2000;
            req.ioTimeoutMs = 4000;
            req.responseTimeoutMs = 4000;
            req.cancel = &stop_;
            if (https && !job.fingerprint.empty()) req.pinFingerprint = job.fingerprint;
            http::ClientResponse res = http::send(req);
            json::Value v;
            DeviceInfo info;
            if (res.transportOk && res.status == 200 && json::parse(res.body, v) && DeviceInfo::fromJson(v, info)) {
                info.port = job.port;
                info.https = https;
                if (https) info.fingerprint = res.peerFingerprint;
                addDevice(info, job.ip);
                ok = true;
                if (job.manual) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    notices_.push_back("Found " + info.alias);
                }
            } else if (!res.transportOk && !job.tryBoth) {
                log("Register with %s failed: %s", job.ip.c_str(), res.error.c_str());
            }
        }
        if (!ok && job.manual) {
            std::lock_guard<std::mutex> lock(mutex_);
            notices_.push_back(util::format("No LocalSend device answered at %s:%u", job.ip.c_str(), unsigned(job.port)));
        }
        if (!ok && job.fromAnnouncement && !hidden) {
            // Fall back to answering over multicast.
            std::lock_guard<std::mutex> lock(mutex_);
            udpReplyPending_ = true;
        }
    }
}

void Core::addDeviceByAddress(const std::string& ip, uint16_t port) {
    RegisterJob job;
    job.ip = ip;
    job.port = port;
    job.tryBoth = true;
    job.manual = true;
    std::lock_guard<std::mutex> lock(mutex_);
    // Ahead of any subnet scan jobs.
    registerJobs_.push_front(job);
}

bool Core::popNotice(std::string& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (notices_.empty()) return false;
    out = notices_.front();
    notices_.pop_front();
    return true;
}

void Core::scanSubnet() {
    if (scanning_.exchange(true)) return;
    scanThread_.join();
    scanThread_.start([this] { scanLoop(); });
}

void Core::scanLoop() {
    uint32_t ip = 0, mask = 0;
    if (!plat::localIpv4(ip, mask)) {
        log("Scan skipped: not connected");
        scanning_ = false;
        return;
    }
    uint32_t hostIp = ntohl(ip);
    uint32_t hostMask = ntohl(mask);
    // Larger subnets are limited to the /24 around this device.
    if (hostMask < 0xFFFFFF00u) hostMask = 0xFFFFFF00u;
    uint32_t network = hostIp & hostMask;
    uint32_t broadcast = network | ~hostMask;
    uint16_t port = settings().port;
    log("Scanning %s/%d", util::ipToString(htonl(network)).c_str(), __builtin_popcount(hostMask));

    std::vector<uint32_t> hosts;
    for (uint32_t h = network + 1; h < broadcast; h++) {
        if (h != hostIp) hosts.push_back(h);
    }

    constexpr size_t kBatch = 24;
    for (size_t start = 0; start < hosts.size() && !stop_; start += kBatch) {
        size_t end = std::min(hosts.size(), start + kBatch);
        std::vector<pollfd> fds;
        std::vector<uint32_t> targets;
        for (size_t i = start; i < end; i++) {
            int fd = socket(AF_INET, SOCK_STREAM, 0);
            if (fd < 0) continue;
            net::setNonBlocking(fd, true);
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(port);
            addr.sin_addr.s_addr = htonl(hosts[i]);
            int r = connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
            if (r != 0 && errno != EINPROGRESS && errno != EWOULDBLOCK) {
                ::close(fd);
                continue;
            }
            pollfd p{};
            p.fd = fd;
            p.events = POLLOUT;
            fds.push_back(p);
            targets.push_back(hosts[i]);
        }
        std::vector<bool> open(fds.size(), false);
        uint64_t deadline = plat::nowMs() + 700;
        size_t pending = fds.size();
        while (pending > 0 && plat::nowMs() < deadline && !stop_) {
            int r = poll(fds.data(), nfds_t(fds.size()), 100);
            if (r <= 0) continue;
            for (size_t i = 0; i < fds.size(); i++) {
                if (fds[i].fd < 0 || !fds[i].revents) continue;
                int err = 0;
                socklen_t len = sizeof(err);
                getsockopt(fds[i].fd, SOL_SOCKET, SO_ERROR, &err, &len);
                open[i] = err == 0 && (fds[i].revents & POLLOUT);
                ::close(fds[i].fd);
                fds[i].fd = -1;
                pending--;
            }
        }
        for (size_t i = 0; i < fds.size(); i++) {
            if (fds[i].fd >= 0) ::close(fds[i].fd);
            if (open[i]) {
                RegisterJob job;
                job.ip = util::ipToString(htonl(targets[i]));
                job.port = port;
                job.tryBoth = true;
                queueRegister(job);
            }
        }
    }
    log("Scan finished");
    scanning_ = false;
}

} // namespace ls
