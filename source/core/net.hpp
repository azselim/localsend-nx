#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace net {

// Waits for `events` on `fd`. A negative timeout waits until the cancel flag is set.
// Returns 1 when ready, 0 on timeout and -1 on error or cancellation.
int waitFd(int fd, short events, int timeoutMs, const std::atomic<bool>* cancel);

// `ip` may also be a host name, which is resolved with a blocking lookup.
int connectTcp(const std::string& ip, uint16_t port, int timeoutMs, const std::atomic<bool>* cancel, std::string* error);
bool setNonBlocking(int fd, bool enable);
void closeFd(int fd);
std::string peerIp(int fd);
// True when the peer has closed its side of the connection.
bool peerClosed(int fd);

class Stream {
public:
    virtual ~Stream() = default;
    // Returns the number of bytes read, 0 at end of stream and -1 on error, timeout or cancellation.
    virtual long read(void* buf, size_t len) = 0;
    virtual bool writeAll(const void* buf, size_t len) = 0;
    virtual void close() = 0;
    virtual int fd() const = 0;

    void setTimeout(int ms) { timeoutMs_ = ms; }
    int timeout() const { return timeoutMs_; }
    void setCancel(const std::atomic<bool>* cancel) { cancel_ = cancel; }
    const std::atomic<bool>* cancelFlag() const { return cancel_; }

protected:
    int timeoutMs_ = 15000;
    const std::atomic<bool>* cancel_ = nullptr;
};

class SocketStream : public Stream {
public:
    explicit SocketStream(int fd) : fd_(fd) {}
    ~SocketStream() override { close(); }

    long read(void* buf, size_t len) override;
    bool writeAll(const void* buf, size_t len) override;
    void close() override;
    int fd() const override { return fd_; }

    // Sends at most `len` bytes once the socket is writable.
    long writeSome(const void* buf, size_t len);

private:
    int fd_;
};

} // namespace net
