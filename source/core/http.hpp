#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "net.hpp"

namespace http {

struct Headers {
    std::vector<std::pair<std::string, std::string>> list;

    // Case-insensitive lookup.
    std::string get(const std::string& name) const;
    bool has(const std::string& name) const;
};

class BufferedReader {
public:
    explicit BufferedReader(net::Stream& stream, size_t capacity = 64 * 1024);

    // Reads a CRLF (or LF) terminated line without the terminator.
    bool readLine(std::string& line, size_t maxLen = 8192);
    // Reads up to `len` bytes, using buffered data first.
    long read(void* buf, size_t len);
    net::Stream& stream() { return stream_; }

private:
    bool fill();

    net::Stream& stream_;
    std::vector<char> buf_;
    size_t pos_ = 0;
    size_t len_ = 0;
};

struct Request {
    std::string method;
    std::string target;
    std::string path;
    std::map<std::string, std::string> query;
    Headers headers;
    bool keepAlive = true;

    std::string param(const std::string& key) const {
        auto it = query.find(key);
        return it == query.end() ? std::string() : it->second;
    }
};

bool readRequestHead(BufferedReader& reader, Request& req);

// Reads a message body framed by Content-Length or chunked transfer encoding.
class BodyReader {
public:
    BodyReader(BufferedReader& reader, const Headers& headers, bool isResponse);

    // Returns bytes read, 0 at the end of the body and -1 on error.
    long read(void* buf, size_t len);
    bool readAll(std::string& out, size_t maxLen);
    // Consumes the remaining body so the connection can be reused.
    bool drain();
    bool finished() const { return done_; }
    bool hasLength() const { return !chunked_ && !untilClose_; }
    uint64_t contentLength() const { return remaining_; }

private:
    BufferedReader& reader_;
    bool chunked_ = false;
    bool untilClose_ = false;
    bool done_ = false;
    uint64_t remaining_ = 0;
    uint64_t chunkLeft_ = 0;
    bool chunkStarted_ = false;
};

const char* statusText(int status);
// `extraHeaders` are complete header lines, each ending in CRLF.
bool writeResponse(net::Stream& stream, int status, const std::string& body, const char* contentType, bool keepAlive,
                   const std::string& extraHeaders = "");
bool writeJsonError(net::Stream& stream, int status, const std::string& message, bool keepAlive);

struct ClientRequest {
    std::string method = "POST";
    bool https = false;
    std::string host;
    uint16_t port = 0;
    std::string target; // path and query

    std::string body;
    std::string contentType;

    // Streamed body. When set, `body` is ignored and exactly `streamSize` bytes are sent.
    std::function<long(void* buf, size_t len)> streamRead;
    uint64_t streamSize = 0;
    std::function<void(uint64_t sent)> progress;

    // Required server certificate fingerprint for HTTPS (case-insensitive), empty to accept any.
    std::string pinFingerprint;
    // For public servers: the HTTPS certificate must be trusted (see tls::loadTrustedRoots) and match `host`.
    bool verifyHost = false;
    std::vector<std::pair<std::string, std::string>> headers;
    // Receives the response body instead of ClientResponse::body. Returning false aborts.
    std::function<bool(const char* data, size_t len, uint64_t total)> sink;

    int connectTimeoutMs = 5000;
    int ioTimeoutMs = 15000;
    // Time allowed for the server to start answering after the body was sent. Negative waits forever.
    int responseTimeoutMs = 15000;
    const std::atomic<bool>* cancel = nullptr;
    size_t maxResponseBody = 8 * 1024 * 1024;
};

struct ClientResponse {
    bool transportOk = false;
    std::string error;
    int status = 0;
    std::string body;
    std::string peerFingerprint;
    Headers headers;
};

ClientResponse send(const ClientRequest& req);

// GET for an https:// URL on a public server, following redirects.
ClientResponse get(const std::string& url, ClientRequest base = ClientRequest());

std::string buildQuery(const std::vector<std::pair<std::string, std::string>>& params);

} // namespace http
