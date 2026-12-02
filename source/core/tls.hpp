#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "net.hpp"

namespace tls {

// Loads the device certificate from `dir`, creating a new self-signed one when missing.
// The fingerprint (uppercase SHA-256 of the DER certificate) identifies this device.
bool initIdentity(const std::string& dir, std::string* error);
const std::string& fingerprint();

// Performs a TLS handshake on a connected socket, presenting the device certificate.
// The server certificate is not chain-verified; callers pin it by its fingerprint.
std::unique_ptr<net::Stream> connectClient(int fd, int timeoutMs, const std::atomic<bool>* cancel,
                                           std::string& peerFingerprint, std::string* error);

// Loads the certificate authorities used by connectVerified, as a PEM bundle.
bool loadTrustedRoots(const std::string& pemPath, std::string* error);

// TLS handshake for a public server: the certificate must chain to a trusted root and match `host`.
std::unique_ptr<net::Stream> connectVerified(int fd, const std::string& host, int timeoutMs, const std::atomic<bool>* cancel,
                                             std::string* error);

// Server side handshake on an accepted socket, presenting the device certificate.
std::unique_ptr<net::Stream> acceptServer(int fd, int timeoutMs, const std::atomic<bool>* cancel, std::string* error);

class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    void update(const void* data, size_t len);
    std::string finishHex(bool upper = false);

private:
    void* ctx_;
};

std::string sha256Hex(const void* data, size_t len, bool upper = false);

} // namespace tls
