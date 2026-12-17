#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "core.hpp"
#include "http.hpp"
#include "json.hpp"
#include "net.hpp"
#include "tls.hpp"
#include "util.hpp"
#include "write_behind.hpp"

namespace ls {

static constexpr int kWorkerCount = 4;
static constexpr size_t kMaxJsonBody = 32 * 1024 * 1024;
static constexpr size_t kMaxMessagePreview = 16 * 1024;
// Received data is written to the SD card in chunks of this size, with up to kWriteQueue waiting per file.
static constexpr size_t kWriteChunk = 1024 * 1024;
static constexpr uint64_t kWriteQueue = 16 * 1024 * 1024;

bool Core::startServer(std::string* error) {
    uint16_t port = settings().port;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        if (error) *error = util::format("socket() failed: %s", strerror(errno));
        return false;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(fd, 16) != 0) {
        std::string msg = util::format("port %u unavailable: %s", unsigned(port), strerror(errno));
        ::close(fd);
        std::lock_guard<std::mutex> lock(mutex_);
        serverRunning_ = false;
        serverError_ = msg;
        if (error) *error = msg;
        return false;
    }
    net::setNonBlocking(fd, true);

    serverStop_ = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        listenFd_ = fd;
        serverRunning_ = true;
        serverError_.clear();
    }
    acceptThread_.start([this] { acceptLoop(); });
    for (int i = 0; i < kWorkerCount; i++) {
        auto* t = new plat::Thread();
        t->start([this] { workerLoop(); }, 512 * 1024);
        workers_.push_back(t);
    }
    log("Server listening on port %u", unsigned(port));
    return true;
}

void Core::stopServer() {
    serverStop_ = true;
    acceptThread_.join();
    for (auto* t : workers_) {
        t->join();
        delete t;
    }
    workers_.clear();
    std::lock_guard<std::mutex> lock(mutex_);
    for (int fd : pendingConns_) net::closeFd(fd);
    pendingConns_.clear();
    if (listenFd_ >= 0) {
        ::close(listenFd_);
        listenFd_ = -1;
    }
    serverRunning_ = false;
}

void Core::acceptLoop() {
    int fd;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fd = listenFd_;
    }
    while (!serverStop_ && !stop_) {
        if (net::waitFd(fd, POLLIN, 250, &serverStop_) != 1) continue;
        sockaddr_in addr{};
        socklen_t len = sizeof(addr);
        int client = accept(fd, reinterpret_cast<sockaddr*>(&addr), &len);
        if (client < 0) continue;
        net::setNonBlocking(client, true);
        int nodelay = 1;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
        std::lock_guard<std::mutex> lock(mutex_);
        if (pendingConns_.size() >= 32) {
            net::closeFd(client);
        } else {
            pendingConns_.push_back(client);
        }
    }
}

void Core::workerLoop() {
    while (!serverStop_ && !stop_) {
        int fd = -1;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!pendingConns_.empty()) {
                fd = pendingConns_.front();
                pendingConns_.pop_front();
            }
        }
        if (fd < 0) {
            plat::sleepMs(20);
            continue;
        }
        handleConnection(fd);
    }
}

void Core::handleConnection(int fd) {
    std::string ip = net::peerIp(fd);
    std::unique_ptr<net::Stream> owned;
    if (settings().encryption) {
        std::string error;
        owned = tls::acceptServer(fd, 10000, &serverStop_, &error);
        if (!owned) {
            log("TLS from %s failed: %s", ip.c_str(), error.c_str());
            return;
        }
    } else {
        owned = std::make_unique<net::SocketStream>(fd);
    }
    net::Stream& stream = *owned;
    stream.setCancel(&serverStop_);
    http::BufferedReader reader(stream);
    bool keepAlive = true;
    int served = 0;
    while (keepAlive && !serverStop_) {
        stream.setTimeout(served == 0 ? 10000 : 15000);
        http::Request req;
        if (!http::readRequestHead(reader, req)) break;
        stream.setTimeout(30000);
        http::BodyReader body(reader, req.headers, false);
        keepAlive = req.keepAlive;
        handleRequest(stream, body, req, ip, keepAlive);
        if (!body.finished()) break;
        served++;
    }
}

void Core::handleRequest(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive) {
    const std::string& path = req.path;
    if (path == kApiRegister && req.method == "POST") {
        handleRegister(s, body, ip, keepAlive);
    } else if (path == kApiInfo) {
        body.drain();
        if (!settings().discoverable) http::writeJsonError(s, 403, "Not discoverable", keepAlive);
        else http::writeResponse(s, 200, self().toJson(DeviceInfo::Shape::RegisterReply).dump(), "application/json", keepAlive);
    } else if (path == kApiPrepareUpload && req.method == "POST") {
        handlePrepareUpload(s, body, req, ip, keepAlive);
    } else if (path == kApiUpload && req.method == "POST") {
        handleUpload(s, body, req, ip, keepAlive);
    } else if (path == kApiPeek && req.method == "POST") {
        handlePeek(s, body, req, ip, keepAlive);
    } else if ((path == "/" || path == "/index.html") && req.method == "GET") {
        body.drain();
        handleWebPage(s, req, keepAlive);
    } else if (path == "/logo.png" && req.method == "GET") {
        body.drain();
        handleLogo(s, keepAlive);
    } else if (path == kApiPrepareDownload && req.method == "POST") {
        handlePrepareDownload(s, body, req, ip, keepAlive);
    } else if (path == kApiDownload && req.method == "GET") {
        body.drain();
        handleDownload(s, req, ip, keepAlive);
    } else if (path == kApiCancel && req.method == "POST") {
        body.drain();
        handleCancel(req);
        http::writeResponse(s, 200, "", nullptr, keepAlive);
    } else {
        if (!body.hasLength() || body.contentLength() > 65536) keepAlive = false;
        else body.drain();
        http::writeJsonError(s, 404, "Not found", keepAlive);
    }
}

void Core::handleRegister(net::Stream& s, http::BodyReader& body, const std::string& ip, bool& keepAlive) {
    std::string text;
    json::Value v;
    DeviceInfo info;
    if (!body.readAll(text, 65536) || !json::parse(text, v) || !DeviceInfo::fromJson(v, info)) {
        keepAlive = false;
        http::writeJsonError(s, 400, "Invalid body", keepAlive);
        return;
    }
    addDevice(info, ip);
    if (!settings().discoverable) {
        http::writeJsonError(s, 403, "Not discoverable", keepAlive);
        return;
    }
    http::writeResponse(s, 200, self().toJson(DeviceInfo::Shape::RegisterReply).dump(), "application/json", keepAlive);
}

void Core::handlePrepareUpload(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive) {
    std::string text;
    json::Value v;
    DeviceInfo sender;
    if (!body.readAll(text, kMaxJsonBody) || !json::parse(text, v) || !DeviceInfo::fromJson(v["info"], sender) ||
        !v["files"].isObject() || v["files"].members().empty()) {
        keepAlive = false;
        http::writeJsonError(s, 400, "Invalid body", keepAlive);
        return;
    }
    std::vector<TransferFile> files;
    for (const auto& kv : v["files"].members()) {
        TransferFile f;
        if (!FileDto::fromJson(kv.second, f.dto)) {
            http::writeJsonError(s, 400, "Invalid body", keepAlive);
            return;
        }
        files.push_back(std::move(f));
    }

    PackageChoice choice = PackageChoice::Ask;
    std::string wanted = req.param("install");
    if (wanted == "save") choice = PackageChoice::Save;
    else if (wanted == "sd") choice = PackageChoice::InstallSdCard;
    else if (wanted == "system") choice = PackageChoice::InstallSystem;

    Settings st = settings();
    bool trusted = trustedBrowser(req);
    if (st.requirePin && !st.pin.empty() && !trusted) {
        std::string pin = req.param("pin");
        if (pin != st.pin) {
            http::writeJsonError(s, 401, pin.empty() ? "PIN required" : "Invalid PIN", keepAlive);
            return;
        }
    }

    // Packages may be installed instead of saved, which is only known once the user answers.
    uint64_t needed = 0, packageBytes = 0, free = 0;
    for (const auto& f : files) {
        if (installer_ && nsp::isPackageName(f.dto.fileName)) packageBytes += f.dto.size;
        else needed += f.dto.size;
    }
    if (plat::freeSpace(st.saveDir, free) && needed > free) {
        log("Declined %s: needs %llu bytes, %llu free", sender.alias.c_str(), (unsigned long long)needed,
            (unsigned long long)free);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            notices_.push_back(util::format("Declined files from %s: they need %s but only %s is free",
                                            sender.alias.c_str(), util::formatSize(needed).c_str(),
                                            util::formatSize(free).c_str()));
        }
        http::writeJsonError(s, 500, "Not enough storage space on the receiver", keepAlive);
        return;
    }

    uint64_t revision;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (incoming_.state == IncomingState::Pending || incoming_.state == IncomingState::Receiving) {
            http::writeJsonError(s, 409, "Blocked by another session", keepAlive);
            return;
        }
        const FileDto& first = files.front().dto;
        if (files.size() == 1 && util::startsWith(first.fileType, "text/") && first.hasPreview &&
            first.preview.size() <= kMaxMessagePreview) {
            messages_.push_back({sender.alias, first.preview, ""});
            HistoryEntry h;
            h.fileName = first.fileName;
            h.text = first.preview;
            h.sender = sender.alias;
            h.size = first.preview.size();
            h.time = int64_t(time(nullptr));
            h.message = true;
            addHistory(h);
            flushHistory();
            http::writeResponse(s, 204, "", nullptr, keepAlive);
            return;
        }
        bool autoAccept = st.quickSave == QuickSave::On || trusted;
        if (st.quickSave == QuickSave::Favorites) {
            // The server is plain HTTP, so a fingerprint alone could be claimed by anyone; the address must match too.
            for (const auto& fav : st.favorites) {
                if (util::iequals(fav.fingerprint, sender.fingerprint) && fav.ip == ip) autoAccept = true;
            }
        }
        Incoming in;
        in.state = IncomingState::Pending;
        in.sender = sender;
        in.senderIp = ip;
        in.files = std::move(files);
        in.autoAccepted = autoAccept;
        in.trustedBrowser = trusted;
        in.canTrust = !trusted && req.param("browser") == "1";
        in.revision = incoming_.revision + 1;
        // Quick save still asks whether game packages are installed or saved, unless the sender chose.
        bool packages = installer_ && std::any_of(in.files.begin(), in.files.end(), [](const TransferFile& f) {
                            return nsp::isPackageName(f.dto.fileName);
                        });
        if (!packages) choice = PackageChoice::Ask;
        in.packageChoice = choice;
        incoming_ = std::move(in);
        decision_ = autoAccept && (!packages || choice != PackageChoice::Ask) ? 1 : 0;
        installChoice_ = choice == PackageChoice::InstallSdCard || choice == PackageChoice::InstallSystem;
        trustChoice_ = false;
        if (installChoice_) storageChoice_ = choice == PackageChoice::InstallSdCard ? nsp::Storage::SdCard : nsp::Storage::System;
        revision = incoming_.revision;
    }
    log("Incoming request from %s (%s)%s", sender.alias.c_str(), ip.c_str(), trusted ? ", a trusted browser" : "");

    int decision = 0;
    while (decision == 0) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (incoming_.revision != revision || incoming_.state != IncomingState::Pending) return;
            decision = decision_;
        }
        if (decision != 0) break;
        if (serverStop_ || net::peerClosed(s.fd())) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (incoming_.revision == revision && incoming_.state == IncomingState::Pending) {
                incoming_.state = IncomingState::Canceled;
                incoming_.message = "The sender canceled the request.";
            }
            keepAlive = false;
            return;
        }
        plat::sleepMs(50);
    }

    if (decision < 0) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (incoming_.revision == revision) incoming_.state = IncomingState::Idle;
        }
        http::writeJsonError(s, 403, "Rejected", keepAlive);
        return;
    }

    bool install, trust;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        install = installChoice_ && installer_;
        trust = trustChoice_ && incoming_.revision == revision && incoming_.canTrust;
    }
    std::string cookie = trust ? trustBrowser(req) : "";
    if (trusted) noteBrowserUsed(req);
    if (!install && packageBytes > 0 && plat::freeSpace(st.saveDir, free) && needed + packageBytes > free) {
        std::string why = util::format("They need %s but only %s is free on the SD card.", util::formatSize(needed + packageBytes).c_str(),
                                       util::formatSize(free).c_str());
        log("Can't save files from %s: %s", sender.alias.c_str(), why.c_str());
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (incoming_.revision == revision) {
                incoming_.state = IncomingState::Failed;
                incoming_.message = why;
                incoming_.finishedMs = plat::nowMs();
            }
        }
        http::writeJsonError(s, 500, "Not enough storage space on the receiver", keepAlive);
        return;
    }

    json::Value reply = json::Value::object();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        incoming_.sessionId = util::uuidV4();
        incoming_.installStorage = storageChoice_;
        for (auto& f : incoming_.files) f.install = install && nsp::isPackageName(f.dto.fileName);
        incoming_.saveDir = settings_.saveDir;
        if (settings_.saveSubfolder == "sender") {
            std::string name = incoming_.sender.alias;
            for (char& ch : name) {
                if (ch == '/' || ch == '\\') ch = '_';
            }
            name = util::sanitizeRelativePath(name);
            incoming_.saveDir = util::joinPath(incoming_.saveDir, name.empty() ? "Unknown" : name);
        } else if (settings_.saveSubfolder == "date") {
            time_t t = time(nullptr);
            char day[16];
            strftime(day, sizeof day, "%Y-%m-%d", localtime(&t));
            incoming_.saveDir = util::joinPath(incoming_.saveDir, day);
        }
        incoming_.state = IncomingState::Receiving;
        incoming_.startedMs = plat::nowMs();
        json::Value tokens = json::Value::object();
        for (auto& f : incoming_.files) {
            f.token = util::randomHex(16);
            tokens.set(f.dto.id, f.token);
        }
        reply.set("sessionId", incoming_.sessionId);
        reply.set("files", tokens);
    }
    http::writeResponse(s, 200, reply.dump(), "application/json", keepAlive, cookie);
}

void Core::updateIncomingFinished() {
    // Caller holds mutex_.
    if (incoming_.state != IncomingState::Receiving) return;
    size_t failed = 0;
    for (const auto& f : incoming_.files) {
        if (f.state == FileState::Queued || f.state == FileState::Transferring) return;
        if (f.state == FileState::Failed) failed++;
    }
    incoming_.finishedMs = plat::nowMs();
    if (failed == 0) {
        incoming_.state = IncomingState::Finished;
    } else {
        incoming_.state = IncomingState::Failed;
        incoming_.message = util::format("%zu of %zu files failed.", failed, incoming_.files.size());
    }
    flushHistory();
}

void Core::handleUpload(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive) {
    std::string sessionId = req.param("sessionId");
    std::string fileId = req.param("fileId");
    std::string token = req.param("token");
    if (sessionId.empty() || fileId.empty() || token.empty()) {
        keepAlive = false;
        http::writeJsonError(s, 400, "Missing parameters", keepAlive);
        return;
    }

    uint64_t revision;
    FileDto dto;
    std::string dest;
    FILE* out = nullptr;
    bool install = false;
    nsp::Storage storage;
    nsp::Installer* installer;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        int status = 0;
        const char* msg = nullptr;
        TransferFile* file = nullptr;
        if (incoming_.state != IncomingState::Receiving) {
            status = 409, msg = "No active session";
        } else if (incoming_.sessionId != sessionId) {
            status = 409, msg = "Blocked by another session";
        } else if (incoming_.senderIp != ip) {
            status = 403, msg = "Invalid IP address";
        } else {
            for (auto& f : incoming_.files) {
                if (f.dto.id == fileId) file = &f;
            }
            if (!file || file->token != token) status = 403, msg = "Invalid token";
            else if (file->state != FileState::Queued) status = 409, msg = "File already received";
        }
        if (status) {
            keepAlive = false;
            http::writeJsonError(s, status, msg, keepAlive);
            return;
        }

        installer = installer_;
        install = file->install && installer;
        storage = incoming_.installStorage;
        if (!install) {
            std::string root = incoming_.saveDir;
            std::string rel = util::sanitizeRelativePath(file->dto.fileName);
            dest = util::uniquePath(util::joinPath(root, rel));
            util::makeDirs(util::parentPath(dest));
            // FAT32 caps plain files just under 4 GB.
            if (file->dto.size >= 0xFFFFFFFFull && plat::createLargeFile(dest)) {
                log("Created %s as a large file", dest.c_str());
                out = fopen(dest.c_str(), "r+b");
            } else {
                out = fopen(dest.c_str(), "wb");
            }
            if (!out) {
                file->state = FileState::Failed;
                file->error = "could not create file";
                updateIncomingFinished();
                keepAlive = false;
                http::writeJsonError(s, 500, "Could not create file", keepAlive);
                log("Could not create %s", dest.c_str());
                return;
            }
            file->path = dest;
        }
        file->state = FileState::Transferring;
        dto = file->dto;
        revision = incoming_.revision;
    }
    auto stillReceiving = [&] {
        std::lock_guard<std::mutex> lock(mutex_);
        return incoming_.revision == revision && incoming_.state == IncomingState::Receiving;
    };

    std::string error;
    std::unique_ptr<nsp::PackageStream> package;
    if (install) {
        // Packages install one at a time, so one sent alongside another waits for it. The grace period
        // covers the moment between one install finishing and the installer being free again.
        for (int idle = 0; !(package = installer->stream(dto.fileName, dto.size, storage));) {
            if (installer->status().state != nsp::InstallStatus::State::Running) idle++;
            if (idle > 20 || !stillReceiving() || serverStop_ || net::peerClosed(s.fd())) {
                error = "another package is still installing";
                break;
            }
            plat::sleepMs(100);
        }
        if (package) log("Installing %s as it arrives", dto.fileName.c_str());
    }

    if (out) setvbuf(out, nullptr, _IONBF, 0);
    tls::Sha256 hasher;
    bool hash = !dto.sha256.empty();
    auto writeError = [&] {
        if (package) return package->error();
        return std::string(dto.size >= 0xFFFFFFFFull ? "file too large for the SD card file system" : "write failed (SD card full?)");
    };
    // The SD card stalls now and then; writing on another thread keeps the connection draining meanwhile.
    WriteBehind writer([&](const char* data, size_t size) {
        if (package ? !package->write(data, size) : fwrite(data, 1, size, out) != size) return false;
        if (hash) hasher.update(data, size);
        return true;
    }, kWriteChunk, std::min<uint64_t>(kWriteQueue, BufferBudget::shared().limit() / 2));
    uint64_t received = 0;
    uint64_t lastReport = 0;
    bool done = !error.empty();
    while (!done) {
        char* chunk = writer.buffer();
        if (!chunk) {
            error = writeError();
            break;
        }
        size_t filled = 0;
        while (filled < writer.chunkSize()) {
            long n = body.read(chunk + filled, writer.chunkSize() - filled);
            if (n < 0) error = "connection lost";
            if (n <= 0) {
                done = true;
                break;
            }
            filled += size_t(n);
        }
        if (!error.empty()) break;
        writer.commit(filled);
        received += filled;
        if (received - lastReport >= 256 * 1024) {
            lastReport = received;
            std::lock_guard<std::mutex> lock(mutex_);
            if (incoming_.revision != revision || incoming_.state != IncomingState::Receiving) {
                error = "canceled";
                break;
            }
            for (auto& f : incoming_.files) {
                if (f.dto.id == fileId) f.transferred = received;
            }
        }
    }
    if (error.empty()) {
        if (!writer.finish()) error = writeError();
    } else {
        writer.abort();
    }
    if (out && fclose(out) != 0 && error.empty()) error = "write failed";
    int status = 200;
    if (error.empty() && hash && !util::iequals(hasher.finishHex(), dto.sha256)) {
        error = "checksum mismatch";
        status = 422;
    }
    nsp::InstallStatus installed;
    if (package && error.empty()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& f : incoming_.files) {
                if (f.dto.id == fileId && incoming_.revision == revision) f.transferred = received;
            }
        }
        if (package->finish()) installed = installer->status();
        else error = package->error();
    }
    package.reset();
    if (!error.empty()) {
        if (out) remove(dest.c_str());
        if (status == 200) status = 500;
        keepAlive = false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (incoming_.revision == revision) {
            for (auto& f : incoming_.files) {
                if (f.dto.id != fileId) continue;
                f.transferred = received;
                f.state = error.empty() ? FileState::Done : FileState::Failed;
                f.error = error;
                if (error.empty() && install) {
                    f.installTitle = installed.title;
                    f.alreadyInstalled = installed.installed == 0;
                } else if (error.empty()) {
                    HistoryEntry h;
                    h.fileName = util::baseName(f.path);
                    h.path = f.path;
                    h.sender = incoming_.sender.alias;
                    h.size = received;
                    h.time = int64_t(time(nullptr));
                    addHistory(h);
                }
            }
            updateIncomingFinished();
        }
    }
    if (!error.empty()) log("Receiving %s failed: %s", dto.fileName.c_str(), error.c_str());
    if (status == 200) {
        http::writeResponse(s, 200, "", nullptr, keepAlive);
    } else {
        http::writeJsonError(s, status, error, keepAlive);
    }
}

void Core::handleCancel(const http::Request& req) {
    std::string sessionId = req.param("sessionId");
    std::lock_guard<std::mutex> lock(mutex_);
    bool active = incoming_.state == IncomingState::Pending || incoming_.state == IncomingState::Receiving;
    if (active && (sessionId.empty() || sessionId == incoming_.sessionId)) {
        incoming_.state = IncomingState::Canceled;
        incoming_.message = "The sender canceled the transfer.";
        incoming_.finishedMs = plat::nowMs();
        cancelStreamedInstall();
    }
    flushHistory();
}

void Core::cancelStreamedInstall() {
    // Caller holds mutex_. A streamed install may be waiting for an answer that will now never come.
    bool streaming = std::any_of(incoming_.files.begin(), incoming_.files.end(),
                                 [](const TransferFile& f) { return f.install && f.state == FileState::Transferring; });
    if (streaming && installer_) installer_->cancel();
}

Incoming Core::incoming() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return incoming_;
}

void Core::decideIncoming(bool accept, bool installPackages, nsp::Storage storage, bool trustBrowser) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (incoming_.state != IncomingState::Pending) return;
    decision_ = accept ? 1 : -1;
    installChoice_ = accept && installPackages;
    trustChoice_ = accept && trustBrowser && incoming_.canTrust;
    storageChoice_ = storage;
    // The sender's choice stands; the user only accepts or declines.
    switch (incoming_.packageChoice) {
        case PackageChoice::Ask: break;
        case PackageChoice::Save: installChoice_ = false; break;
        case PackageChoice::InstallSdCard: installChoice_ = accept; storageChoice_ = nsp::Storage::SdCard; break;
        case PackageChoice::InstallSystem: installChoice_ = accept; storageChoice_ = nsp::Storage::System; break;
    }
}

void Core::setPackageInstaller(nsp::Installer* installer) {
    std::lock_guard<std::mutex> lock(mutex_);
    installer_ = installer;
}

void Core::cancelIncoming() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (incoming_.state == IncomingState::Pending) {
        decision_ = -1;
    } else if (incoming_.state == IncomingState::Receiving) {
        incoming_.state = IncomingState::Canceled;
        incoming_.message = "You canceled the transfer.";
        incoming_.finishedMs = plat::nowMs();
        cancelStreamedInstall();
    }
    flushHistory();
}

void Core::closeIncoming() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (incoming_.state != IncomingState::Pending && incoming_.state != IncomingState::Receiving) {
        incoming_.state = IncomingState::Idle;
    }
}

bool Core::popMessage(ReceivedMessage& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (messages_.empty()) return false;
    out = messages_.front();
    messages_.pop_front();
    return true;
}

} // namespace ls
