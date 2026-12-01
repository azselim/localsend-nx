#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

#include "core.hpp"
#include "http.hpp"
#include "json.hpp"
#include "util.hpp"

namespace ls {

static constexpr size_t kMaxMessagePreview = 16 * 1024;

static void collectFiles(const std::string& path, const std::string& relName, std::vector<TransferFile>& out, int depth) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        if (depth > 16) return;
        DIR* dir = opendir(path.c_str());
        if (!dir) return;
        while (dirent* e = readdir(dir)) {
            std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            collectFiles(util::joinPath(path, name), relName + "/" + name, out, depth + 1);
        }
        closedir(dir);
        return;
    }
    TransferFile f;
    f.path = path;
    f.dto.id = util::uuidV4();
    f.dto.fileName = relName;
    f.dto.size = uint64_t(st.st_size);
    f.dto.fileType = util::mimeType(relName);
    if (st.st_mtime > 0) f.dto.modified = util::isoTime(st.st_mtime);
    out.push_back(std::move(f));
}

std::vector<TransferFile> Core::buildTransferFiles(const std::vector<SendItem>& items) {
    std::vector<TransferFile> files;
    for (const auto& item : items) {
        if (item.isText) {
            TransferFile f;
            f.dto.id = util::uuidV4();
            f.dto.fileName = util::uuidV4() + ".txt";
            f.dto.size = item.text.size();
            f.dto.fileType = "text/plain";
            f.text = item.text;
            if (items.size() == 1 && item.text.size() <= kMaxMessagePreview) {
                f.dto.preview = item.text;
                f.dto.hasPreview = true;
            }
            files.push_back(std::move(f));
        } else {
            collectFiles(item.path, util::baseName(item.path), files, 0);
        }
    }
    return files;
}

bool Core::startSend(const Device& target, const std::vector<SendItem>& items, std::string* error) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (outgoing_.state == OutgoingState::Waiting || outgoing_.state == OutgoingState::NeedPin ||
            outgoing_.state == OutgoingState::Sending) {
            if (error) *error = "A transfer is already running.";
            return false;
        }
    }
    sendThread_.join();

    std::vector<TransferFile> files = buildTransferFiles(items);
    if (files.empty()) {
        if (error) *error = "Nothing to send.";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        Outgoing out;
        out.state = OutgoingState::Waiting;
        out.target = target;
        out.files = std::move(files);
        out.startedMs = plat::nowMs();
        out.revision = outgoing_.revision + 1;
        outgoing_ = std::move(out);
        pin_.clear();
        pinSubmitted_ = false;
    }
    sendCancel_ = false;
    sendThread_.start([this] { sendLoop(); }, 512 * 1024);
    return true;
}

Outgoing Core::outgoing() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return outgoing_;
}

void Core::submitPin(const std::string& pin) {
    std::lock_guard<std::mutex> lock(mutex_);
    pin_ = pin;
    pinSubmitted_ = true;
}

void Core::cancelSend() {
    sendCancel_ = true;
}

void Core::closeOutgoing() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (outgoing_.state != OutgoingState::Waiting && outgoing_.state != OutgoingState::NeedPin &&
        outgoing_.state != OutgoingState::Sending) {
        outgoing_.state = OutgoingState::Idle;
    }
}

void Core::finishOutgoing(OutgoingState state, const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    outgoing_.state = state;
    outgoing_.message = message;
    outgoing_.finishedMs = plat::nowMs();
}

bool Core::waitForPin(std::string& pin) {
    while (!sendCancel_ && !stop_) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (pinSubmitted_) {
                pinSubmitted_ = false;
                pin = pin_;
                outgoing_.state = OutgoingState::Waiting;
                return true;
            }
        }
        plat::sleepMs(50);
    }
    return false;
}

static std::string errorMessage(const http::ClientResponse& res) {
    json::Value v;
    if (json::parse(res.body, v) && v["message"].isString()) return v["message"].asString();
    return util::format("HTTP %d", res.status);
}

void Core::sendLoop() {
    Device target;
    std::vector<TransferFile> files;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        target = outgoing_.target;
        files = outgoing_.files;
    }

    json::Value payload = json::Value::object();
    payload.set("info", self().toJson(DeviceInfo::Shape::Register));
    json::Value fileMap = json::Value::object();
    for (const auto& f : files) fileMap.set(f.dto.id, f.dto.toJson());
    payload.set("files", fileMap);
    std::string body = payload.dump();

    std::string pinFingerprint = target.info.https ? target.info.fingerprint : "";
    std::string pin;
    std::string sessionId;
    json::Value tokens;
    log("Sending %zu file(s) to %s (%s)", files.size(), target.info.alias.c_str(), target.ip.c_str());

    while (true) {
        http::ClientRequest req;
        req.https = target.info.https;
        req.host = target.ip;
        req.port = target.info.port;
        req.target = std::string(kApiPrepareUpload) + (pin.empty() ? "" : http::buildQuery({{"pin", pin}}));
        req.body = body;
        req.contentType = "application/json";
        req.pinFingerprint = pinFingerprint;
        req.responseTimeoutMs = -1; // the receiver has to accept first
        req.cancel = &sendCancel_;
        http::ClientResponse res = http::send(req);

        if (sendCancel_) {
            finishOutgoing(OutgoingState::Canceled, "Canceled.");
            return;
        }
        if (!res.transportOk) {
            finishOutgoing(OutgoingState::Failed, "Could not reach " + target.info.alias + ": " + res.error);
            log("prepare-upload failed: %s", res.error.c_str());
            return;
        }
        if (res.status == 200) {
            json::Value v;
            if (!json::parse(res.body, v) || !v["sessionId"].isString() || !v["files"].isObject()) {
                finishOutgoing(OutgoingState::Failed, "The receiver sent an invalid response.");
                return;
            }
            sessionId = v["sessionId"].asString();
            tokens = v["files"];
            break;
        }
        if (res.status == 204) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (auto& f : outgoing_.files) {
                    f.state = FileState::Done;
                    f.transferred = f.dto.size;
                }
            }
            finishOutgoing(OutgoingState::Finished, "Delivered.");
            return;
        }
        if (res.status == 401) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                outgoing_.state = OutgoingState::NeedPin;
                outgoing_.pinRejected = !pin.empty();
            }
            if (!waitForPin(pin)) {
                finishOutgoing(OutgoingState::Canceled, "Canceled.");
                return;
            }
            continue;
        }
        if (res.status == 403) {
            finishOutgoing(OutgoingState::Declined, target.info.alias + " declined the transfer.");
        } else if (res.status == 409) {
            finishOutgoing(OutgoingState::Busy, target.info.alias + " is busy with another transfer.");
        } else if (res.status == 429) {
            finishOutgoing(OutgoingState::Failed, "Too many requests. Try again later.");
        } else {
            finishOutgoing(OutgoingState::Failed, "The receiver answered: " + errorMessage(res));
        }
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        outgoing_.sessionId = sessionId;
        outgoing_.state = OutgoingState::Sending;
        outgoing_.startedMs = plat::nowMs();
        for (auto& f : outgoing_.files) {
            if (!tokens[f.dto.id].isString()) f.state = FileState::Skipped;
        }
    }

    size_t failed = 0;
    std::string lastError;
    for (const auto& file : files) {
        const json::Value& token = tokens[file.dto.id];
        if (!token.isString()) continue;
        auto setState = [&](FileState state, uint64_t transferred, const std::string& error) {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& f : outgoing_.files) {
                if (f.dto.id != file.dto.id) continue;
                f.state = state;
                f.transferred = transferred;
                f.error = error;
            }
        };
        setState(FileState::Transferring, 0, "");

        FILE* in = nullptr;
        size_t textPos = 0;
        if (file.text.empty() && !file.path.empty()) {
            in = fopen(file.path.c_str(), "rb");
            if (!in) {
                setState(FileState::Failed, 0, "could not open file");
                failed++;
                lastError = "Could not open " + file.dto.fileName;
                continue;
            }
            setvbuf(in, nullptr, _IOFBF, 512 * 1024);
        }

        http::ClientRequest req;
        req.https = target.info.https;
        req.host = target.ip;
        req.port = target.info.port;
        req.target = std::string(kApiUpload) +
                     http::buildQuery({{"sessionId", sessionId}, {"fileId", file.dto.id}, {"token", token.asString()}});
        req.contentType = "application/octet-stream";
        req.pinFingerprint = pinFingerprint;
        req.streamSize = file.dto.size;
        req.streamRead = [&](void* buf, size_t len) -> long {
            if (in) return long(fread(buf, 1, len, in));
            size_t n = std::min(len, file.text.size() - textPos);
            memcpy(buf, file.text.data() + textPos, n);
            textPos += n;
            return long(n);
        };
        uint64_t lastReport = 0;
        req.progress = [&](uint64_t sent) {
            if (sent - lastReport < 128 * 1024 && sent != file.dto.size) return;
            lastReport = sent;
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& f : outgoing_.files) {
                if (f.dto.id == file.dto.id) f.transferred = sent;
            }
        };
        req.ioTimeoutMs = 30000;
        req.responseTimeoutMs = 120000;
        req.cancel = &sendCancel_;
        http::ClientResponse res = http::send(req);
        if (in) fclose(in);

        if (sendCancel_) {
            setState(FileState::Failed, 0, "canceled");
            std::atomic<bool> noCancel{false};
            http::ClientRequest cancel;
            cancel.https = target.info.https;
            cancel.host = target.ip;
            cancel.port = target.info.port;
            cancel.target = std::string(kApiCancel) + http::buildQuery({{"sessionId", sessionId}});
            cancel.pinFingerprint = pinFingerprint;
            cancel.connectTimeoutMs = 2000;
            cancel.responseTimeoutMs = 2000;
            cancel.cancel = &noCancel;
            http::send(cancel);
            finishOutgoing(OutgoingState::Canceled, "Canceled.");
            return;
        }
        if (!res.transportOk) {
            setState(FileState::Failed, 0, res.error);
            finishOutgoing(OutgoingState::Failed, "Connection lost: " + res.error);
            log("upload of %s failed: %s", file.dto.fileName.c_str(), res.error.c_str());
            return;
        }
        if (res.status != 200) {
            std::string msg = errorMessage(res);
            setState(FileState::Failed, 0, msg);
            failed++;
            lastError = msg;
            if (res.status == 403 || res.status == 409) {
                finishOutgoing(OutgoingState::Failed, "The receiver stopped the transfer.");
                return;
            }
            continue;
        }
        setState(FileState::Done, file.dto.size, "");
    }

    if (failed == 0) {
        finishOutgoing(OutgoingState::Finished, "All files sent.");
    } else {
        finishOutgoing(OutgoingState::Failed, util::format("%zu file(s) failed. %s", failed, lastError.c_str()));
    }
}

} // namespace ls
