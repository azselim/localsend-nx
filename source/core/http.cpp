#include "http.hpp"

#include <cstdlib>
#include <cstring>

#include "json.hpp"
#include "tls.hpp"
#include "util.hpp"

namespace http {

std::string Headers::get(const std::string& name) const {
    for (const auto& kv : list) {
        if (util::iequals(kv.first, name)) return kv.second;
    }
    return "";
}

bool Headers::has(const std::string& name) const {
    for (const auto& kv : list) {
        if (util::iequals(kv.first, name)) return true;
    }
    return false;
}

BufferedReader::BufferedReader(net::Stream& stream, size_t capacity) : stream_(stream), buf_(capacity) {}

bool BufferedReader::fill() {
    if (pos_ < len_) return true;
    long n = stream_.read(buf_.data(), buf_.size());
    if (n <= 0) return false;
    pos_ = 0;
    len_ = size_t(n);
    return true;
}

bool BufferedReader::readLine(std::string& line, size_t maxLen) {
    line.clear();
    while (true) {
        if (!fill()) return false;
        const char* start = buf_.data() + pos_;
        const char* nl = static_cast<const char*>(memchr(start, '\n', len_ - pos_));
        size_t take = nl ? size_t(nl - start) : len_ - pos_;
        line.append(start, take);
        pos_ += take;
        if (nl) {
            pos_++;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            return true;
        }
        if (line.size() > maxLen) return false;
    }
}

long BufferedReader::read(void* buf, size_t len) {
    if (len == 0) return 0;
    if (pos_ >= len_) {
        // Large reads bypass the buffer.
        if (len >= buf_.size()) return stream_.read(buf, len);
        long n = stream_.read(buf_.data(), buf_.size());
        if (n <= 0) return n;
        pos_ = 0;
        len_ = size_t(n);
    }
    size_t n = std::min(len, len_ - pos_);
    memcpy(buf, buf_.data() + pos_, n);
    pos_ += n;
    return long(n);
}

static void parseQuery(const std::string& qs, std::map<std::string, std::string>& out) {
    for (const auto& part : util::split(qs, '&')) {
        if (part.empty()) continue;
        size_t eq = part.find('=');
        if (eq == std::string::npos) {
            out[util::urlDecode(part)] = "";
        } else {
            out[util::urlDecode(part.substr(0, eq))] = util::urlDecode(part.substr(eq + 1));
        }
    }
}

bool readRequestHead(BufferedReader& reader, Request& req) {
    std::string line;
    // Tolerate stray empty lines between keep-alive requests.
    do {
        if (!reader.readLine(line)) return false;
    } while (line.empty());

    size_t sp1 = line.find(' ');
    size_t sp2 = line.rfind(' ');
    if (sp1 == std::string::npos || sp2 == sp1) return false;
    req.method = line.substr(0, sp1);
    req.target = line.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string version = line.substr(sp2 + 1);

    size_t q = req.target.find('?');
    req.path = q == std::string::npos ? req.target : req.target.substr(0, q);
    req.query.clear();
    if (q != std::string::npos) parseQuery(req.target.substr(q + 1), req.query);

    req.headers.list.clear();
    for (int i = 0; i < 128; i++) {
        if (!reader.readLine(line)) return false;
        if (line.empty()) break;
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        req.headers.list.emplace_back(util::trim(line.substr(0, colon)), util::trim(line.substr(colon + 1)));
    }

    std::string conn = util::toLower(req.headers.get("connection"));
    if (version == "HTTP/1.0") {
        req.keepAlive = conn.find("keep-alive") != std::string::npos;
    } else {
        req.keepAlive = conn.find("close") == std::string::npos;
    }
    return true;
}

BodyReader::BodyReader(BufferedReader& reader, const Headers& headers, bool isResponse) : reader_(reader) {
    std::string te = util::toLower(headers.get("transfer-encoding"));
    if (te.find("chunked") != std::string::npos) {
        chunked_ = true;
    } else if (headers.has("content-length")) {
        remaining_ = strtoull(headers.get("content-length").c_str(), nullptr, 10);
        done_ = remaining_ == 0;
    } else if (isResponse) {
        untilClose_ = true;
    } else {
        done_ = true;
    }
}

long BodyReader::read(void* buf, size_t len) {
    if (done_ || len == 0) return 0;
    if (untilClose_) {
        long n = reader_.read(buf, len);
        if (n <= 0) {
            done_ = true;
            return 0;
        }
        return n;
    }
    if (!chunked_) {
        size_t want = size_t(std::min<uint64_t>(len, remaining_));
        long n = reader_.read(buf, want);
        if (n <= 0) return -1;
        remaining_ -= uint64_t(n);
        if (remaining_ == 0) done_ = true;
        return n;
    }
    if (chunkLeft_ == 0) {
        std::string line;
        if (chunkStarted_) {
            if (!reader_.readLine(line) || !line.empty()) return -1;
        }
        if (!reader_.readLine(line)) return -1;
        size_t semi = line.find(';');
        if (semi != std::string::npos) line = line.substr(0, semi);
        line = util::trim(line);
        if (line.empty()) return -1;
        char* end = nullptr;
        chunkLeft_ = strtoull(line.c_str(), &end, 16);
        if (!end || *end) return -1;
        chunkStarted_ = true;
        if (chunkLeft_ == 0) {
            // Skip trailers.
            do {
                if (!reader_.readLine(line)) return -1;
            } while (!line.empty());
            done_ = true;
            return 0;
        }
    }
    size_t want = size_t(std::min<uint64_t>(len, chunkLeft_));
    long n = reader_.read(buf, want);
    if (n <= 0) return -1;
    chunkLeft_ -= uint64_t(n);
    return n;
}

bool BodyReader::readAll(std::string& out, size_t maxLen) {
    char buf[16384];
    while (!done_) {
        long n = read(buf, sizeof(buf));
        if (n < 0) return false;
        if (n == 0) break;
        if (out.size() + size_t(n) > maxLen) return false;
        out.append(buf, size_t(n));
    }
    return true;
}

bool BodyReader::drain() {
    char buf[16384];
    while (!done_) {
        long n = read(buf, sizeof(buf));
        if (n < 0) return false;
        if (n == 0) break;
    }
    return true;
}

const char* statusText(int status) {
    switch (status) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 422: return "Unprocessable Entity";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        default: return "Unknown";
    }
}

bool writeResponse(net::Stream& stream, int status, const std::string& body, const char* contentType, bool keepAlive,
                   const std::string& extraHeaders) {
    std::string head = util::format("HTTP/1.1 %d %s\r\n", status, statusText(status));
    head += extraHeaders;
    if (contentType && !body.empty()) head += util::format("Content-Type: %s\r\n", contentType);
    head += util::format("Content-Length: %zu\r\n", body.size());
    head += keepAlive ? "Connection: keep-alive\r\n" : "Connection: close\r\n";
    head += "\r\n";
    head += body;
    return stream.writeAll(head.data(), head.size());
}

bool writeJsonError(net::Stream& stream, int status, const std::string& message, bool keepAlive) {
    json::Value body = json::Value::object();
    body.set("message", message);
    return writeResponse(stream, status, body.dump(), "application/json", keepAlive);
}

std::string buildQuery(const std::vector<std::pair<std::string, std::string>>& params) {
    std::string out;
    for (const auto& kv : params) {
        out += out.empty() ? "?" : "&";
        out += util::urlEncode(kv.first) + "=" + util::urlEncode(kv.second);
    }
    return out;
}

static bool readResponse(net::Stream& stream, const ClientRequest& req, ClientResponse& res) {
    BufferedReader reader(stream, 16 * 1024);
    std::string line;
    stream.setTimeout(req.responseTimeoutMs);
    if (!reader.readLine(line)) {
        res.error = (req.cancel && req.cancel->load()) ? "canceled" : "no response from device";
        return false;
    }
    stream.setTimeout(req.ioTimeoutMs);
    size_t sp = line.find(' ');
    if (!util::startsWith(line, "HTTP/") || sp == std::string::npos) {
        res.error = "invalid response";
        return false;
    }
    res.status = atoi(line.c_str() + sp + 1);
    Headers& headers = res.headers;
    for (int i = 0; i < 128; i++) {
        if (!reader.readLine(line)) {
            res.error = "connection closed";
            return false;
        }
        if (line.empty()) break;
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            headers.list.emplace_back(util::trim(line.substr(0, colon)), util::trim(line.substr(colon + 1)));
        }
    }
    if (res.status == 204 || res.status == 304 || req.method == "HEAD") return true;
    BodyReader body(reader, headers, true);
    if (req.sink && res.status >= 200 && res.status < 300) {
        std::vector<char> buf(64 * 1024);
        uint64_t total = body.hasLength() ? body.contentLength() : 0;
        while (true) {
            long n = body.read(buf.data(), buf.size());
            if (n == 0) return true;
            if (n < 0) {
                res.error = (req.cancel && req.cancel->load()) ? "canceled" : "connection lost while downloading";
                return false;
            }
            if (!req.sink(buf.data(), size_t(n), total)) {
                res.error = "canceled";
                return false;
            }
        }
    }
    if (!body.readAll(res.body, req.maxResponseBody)) {
        res.error = "could not read response body";
        return false;
    }
    return true;
}

ClientResponse send(const ClientRequest& req) {
    ClientResponse res;
    int fd = net::connectTcp(req.host, req.port, req.connectTimeoutMs, req.cancel, &res.error);
    if (fd < 0) return res;

    std::unique_ptr<net::Stream> stream;
    if (req.https && req.verifyHost) {
        stream = tls::connectVerified(fd, req.host, 15000, req.cancel, &res.error);
        if (!stream) return res;
    } else if (req.https) {
        stream = tls::connectClient(fd, req.connectTimeoutMs > 0 ? std::max(req.connectTimeoutMs, 8000) : 8000, req.cancel,
                                    res.peerFingerprint, &res.error);
        if (!stream) return res;
        if (!req.pinFingerprint.empty() && !util::iequals(req.pinFingerprint, res.peerFingerprint)) {
            res.error = "certificate does not match the device fingerprint";
            return res;
        }
    } else {
        stream = std::make_unique<net::SocketStream>(fd);
    }
    stream->setTimeout(req.ioTimeoutMs);
    stream->setCancel(req.cancel);

    bool streaming = static_cast<bool>(req.streamRead);
    uint64_t length = streaming ? req.streamSize : req.body.size();
    bool defaultPort = req.port == (req.https ? 443 : 80);
    std::string host = defaultPort ? req.host : util::format("%s:%u", req.host.c_str(), unsigned(req.port));
    std::string head = util::format("%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: localsend-nx\r\nConnection: close\r\n",
                                    req.method.c_str(), req.target.c_str(), host.c_str());
    bool hasAccept = false;
    for (const auto& kv : req.headers) {
        head += kv.first + ": " + kv.second + "\r\n";
        if (util::iequals(kv.first, "Accept")) hasAccept = true;
    }
    if (!hasAccept) head += "Accept: */*\r\n";
    if (req.method != "GET" || length > 0) head += util::format("Content-Length: %llu\r\n", (unsigned long long)length);
    if (!req.contentType.empty()) head += "Content-Type: " + req.contentType + "\r\n";
    head += "\r\n";

    bool writeOk;
    if (!streaming) {
        head += req.body;
        writeOk = stream->writeAll(head.data(), head.size());
    } else {
        writeOk = stream->writeAll(head.data(), head.size());
        std::vector<char> buf(128 * 1024);
        uint64_t sent = 0;
        while (writeOk && sent < length) {
            size_t want = size_t(std::min<uint64_t>(buf.size(), length - sent));
            long n = req.streamRead(buf.data(), want);
            if (n <= 0) {
                res.error = "could not read file";
                return res;
            }
            writeOk = stream->writeAll(buf.data(), size_t(n));
            sent += uint64_t(n);
            if (writeOk && req.progress) req.progress(sent);
        }
    }

    if (req.cancel && req.cancel->load()) {
        res.error = "canceled";
        return res;
    }

    if (!writeOk) {
        // The server may have answered early (e.g. rejected the upload) and closed the connection.
        ClientRequest quick = req;
        quick.responseTimeoutMs = 1000;
        if (readResponse(*stream, quick, res)) {
            res.transportOk = true;
            return res;
        }
        res.error = "connection lost while sending";
        res.status = 0;
        return res;
    }

    if (readResponse(*stream, req, res)) res.transportOk = true;
    return res;
}

ClientResponse get(const std::string& url, ClientRequest base) {
    base.method = "GET";
    base.https = true;
    base.verifyHost = true;
    base.port = 443;
    base.connectTimeoutMs = std::max(base.connectTimeoutMs, 10000);
    base.ioTimeoutMs = std::max(base.ioTimeoutMs, 30000);
    base.responseTimeoutMs = std::max(base.responseTimeoutMs, 30000);
    std::string next = url;
    for (int hop = 0; hop < 5; hop++) {
        if (!util::startsWith(next, "https://")) {
            ClientResponse res;
            res.error = "only https links are allowed";
            return res;
        }
        std::string rest = next.substr(8);
        size_t slash = rest.find('/');
        base.host = rest.substr(0, slash);
        base.target = slash == std::string::npos ? "/" : rest.substr(slash);
        ClientResponse res = send(base);
        if (!res.transportOk || res.status < 300 || res.status >= 400 || res.headers.get("Location").empty()) return res;
        next = res.headers.get("Location");
    }
    ClientResponse res;
    res.error = "too many redirects";
    return res;
}

} // namespace http
