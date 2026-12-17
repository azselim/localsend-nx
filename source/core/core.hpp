#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "nsp.hpp"
#include "platform.hpp"
#include "protocol.hpp"
#include "settings.hpp"

namespace net {
class Stream;
}
namespace http {
class BodyReader;
struct Request;
}

namespace ls {

class TitleLookup;

struct Device {
    DeviceInfo info;
    std::string ip;
    uint64_t lastSeenMs = 0;
    bool favorite = false;
    // False for a favorite that has not been seen since startup; it is shown from its last known details.
    bool online = true;
};

enum class FileState { Queued, Skipped, Transferring, Done, Failed };

struct TransferFile {
    FileDto dto;
    std::string path;  // source path when sending, destination path when receiving
    std::string text;  // content of a text item when sending
    std::string token;
    FileState state = FileState::Queued;
    uint64_t transferred = 0;
    std::string error;
    // Receiving a package that is installed as it arrives instead of saved; installTitle is set once it's in.
    bool install = false;
    bool alreadyInstalled = false;
    std::string installTitle;
};

struct TransferTotals {
    uint64_t totalBytes = 0;
    uint64_t doneBytes = 0;
    size_t files = 0;
    size_t finishedFiles = 0;
    size_t failedFiles = 0;
};
TransferTotals totals(const std::vector<TransferFile>& files);

enum class IncomingState { Idle, Pending, Receiving, Finished, Canceled, Failed };

// What the sender asked to happen to packages; the browser page lets them choose.
enum class PackageChoice { Ask, Save, InstallSdCard, InstallSystem };

struct Incoming {
    IncomingState state = IncomingState::Idle;
    DeviceInfo sender;
    std::string senderIp;
    std::string sessionId;
    std::string saveDir;
    std::vector<TransferFile> files;
    uint64_t startedMs = 0;
    uint64_t finishedMs = 0;
    std::string message;
    bool autoAccepted = false;
    bool trustedBrowser = false;  // accepted because the browser was trusted before
    bool canTrust = false;        // from the browser page, which can be remembered with decideIncoming
    PackageChoice packageChoice = PackageChoice::Ask;
    nsp::Storage installStorage = nsp::Storage::SdCard;
    uint64_t revision = 0;
};

enum class OutgoingState { Idle, Waiting, NeedPin, Sending, Finished, Declined, Busy, Failed, Canceled };

struct Outgoing {
    OutgoingState state = OutgoingState::Idle;
    Device target;
    std::vector<TransferFile> files;
    std::string sessionId;
    std::string message;
    uint64_t startedMs = 0;
    uint64_t finishedMs = 0;
    bool pinRejected = false;
    uint64_t revision = 0;
};

enum class VisitorState { Pending, Allowed, Denied };

// A web browser that opened the share link.
struct ShareVisitor {
    std::string ip;
    VisitorState state = VisitorState::Pending;
    int downloads = 0;
};

// Files offered to web browsers through the download API ("share via link").
struct Share {
    bool active = false;
    std::string sessionId;
    std::vector<TransferFile> files;  // left empty in Core::share() snapshots
    size_t fileCount = 0;
    uint64_t totalBytes = 0;
    std::vector<ShareVisitor> visitors;
    uint64_t revision = 0;
};

struct SendItem {
    std::string path;  // file or folder
    std::string text;
    bool isText = false;
};

struct ReceivedMessage {
    std::string alias;
    std::string text;
    std::string title;  // set for app notes such as help text, empty for received messages
};

// A received file or text message, newest first in Core::history().
struct HistoryEntry {
    std::string fileName;
    std::string path;  // empty for messages
    std::string text;  // message content
    std::string sender;
    uint64_t size = 0;
    int64_t time = 0;  // unix seconds
    bool message = false;
};

struct NetworkStatus {
    std::string ip;
    bool serverRunning = false;
    std::string serverError;
    bool multicastOk = false;
    std::string multicastError;
};

class Core {
public:
    Core();
    ~Core();

    // Loads settings and the device certificate, then starts the server and discovery.
    bool start(std::string* error);
    void stop();

    Settings settings() const;
    // Whether there were no settings when the app started, as on its first run.
    bool firstRun() const { return firstRun_; }
    void applySettings(const Settings& s);
    DeviceInfo self() const;
    NetworkStatus networkStatus() const;

    // Favorites first (including offline ones), then other devices in the order they were found.
    std::vector<Device> devices() const;
    void setFavorite(const Device& device, bool favorite);
    // Clears the device list (optionally) and announces this device again.
    void refreshDevices(bool clear);
    // Probes every host of the local subnet, for networks without multicast.
    void scanSubnet();
    bool scanning() const { return scanning_.load(); }
    // Looks for a LocalSend device at a typed address, trying HTTPS and then HTTP.
    void addDeviceByAddress(const std::string& ip, uint16_t port);
    // Short status messages for the user, such as the result of addDeviceByAddress.
    bool popNotice(std::string& out);

    Incoming incoming() const;
    // With installPackages, .nsp files are installed to `storage` as they arrive instead of being saved. A choice the
    // sender made (Incoming::packageChoice) takes precedence. With trustBrowser, a browser that sent the request
    // (Incoming::canTrust) is accepted without asking from then on.
    void decideIncoming(bool accept, bool installPackages = false, nsp::Storage storage = nsp::Storage::SdCard, bool trustBrowser = false);
    void setPackageInstaller(nsp::Installer* installer);
    void cancelIncoming();
    void closeIncoming();
    bool popMessage(ReceivedMessage& out);

    std::vector<HistoryEntry> history() const;
    void removeHistory(size_t index);
    void clearHistory();
    // Points history entries at a received file's new location after it was moved.
    void moveHistoryPath(const std::string& from, const std::string& to);

    bool startSend(const Device& target, const std::vector<SendItem>& items, std::string* error);
    Outgoing outgoing() const;
    void submitPin(const std::string& pin);
    void cancelSend();
    void closeOutgoing();

    // Share via link: browsers on the network can download the items after the user allows them.
    bool startShare(const std::vector<SendItem>& items, std::string* error);
    void stopShare();
    Share share() const;
    void decideVisitor(const std::string& ip, bool allow);
    // Address to open in a browser, for both sharing and receiving from a browser.
    std::string webAddress() const;
    // The address with a secret that makes the browser opening it trusted, for QR codes shown on screen.
    std::string webLink() const;
    // Where the browser page's images are read from.
    void setAssetDir(const std::string& dir);

    // What the browser page found out about a package before sending it.
    bool packagePeek(const std::string& ip, const std::string& name, uint64_t size, nsp::PackageInfo& out) const;
    // Online game names and icons, also for the browser page.
    void setTitleLookup(std::shared_ptr<TitleLookup> titles);

    std::vector<std::string> logLines() const;
    void log(const char* fmt, ...) __attribute__((format(printf, 2, 3)));

private:
    struct RegisterJob {
        std::string ip;
        uint16_t port = 0;
        bool https = true;
        bool tryBoth = false;
        std::string fingerprint;
        bool fromAnnouncement = false;
        bool manual = false;  // added by the user, who gets told whether it worked
    };

    void addDevice(const DeviceInfo& info, const std::string& ip);
    std::string settingsPath() const;
    // History; callers of addHistory and saveHistory hold mutex_.
    void loadHistory();
    void addHistory(const HistoryEntry& e);
    void saveHistory();
    // Written when a transfer ends rather than once per file.
    void flushHistory();
    bool historyDirty_ = false;
    std::vector<HistoryEntry> history_;

    // Receiving
    bool startServer(std::string* error);
    void stopServer();
    void acceptLoop();
    void workerLoop();
    void handleConnection(int fd);
    void handleRequest(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive);
    void handleRegister(net::Stream& s, http::BodyReader& body, const std::string& ip, bool& keepAlive);
    void handlePrepareUpload(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive);
    void handleUpload(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive);
    void handleCancel(const http::Request& req);
    void handleWebPage(net::Stream& s, const http::Request& req, bool& keepAlive);
    // Whether the request carries the cookie of a trusted browser.
    bool trustedBrowser(const http::Request& req) const;
    // Records that the trusted browser that sent `req` started a transfer.
    void noteBrowserUsed(const http::Request& req);
    // Remembers the browser that sent `req`; returns the Set-Cookie header line it keeps the secret in.
    std::string trustBrowser(const http::Request& req);
    void handleLogo(net::Stream& s, bool& keepAlive);
    void handlePeek(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive);
    void handlePrepareDownload(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive);
    void handleDownload(net::Stream& s, const http::Request& req, const std::string& ip, bool& keepAlive);
    static std::vector<TransferFile> buildTransferFiles(const std::vector<SendItem>& items);
    void updateIncomingFinished();
    // Everything known about a package for the browser page: from inside it, the console, online or its name.
    nsp::PackageInfo describePackage(nsp::Installer* installer, const std::string& name, const nsp::PackageInfo& peeked, bool lookUp);
    void cancelStreamedInstall();

    // Discovery
    void discoveryLoop();
    void registerLoop();
    void scanLoop();
    int openMulticastSocket(uint32_t localIp, uint16_t port, const std::string& group, std::string* error);
    void sendMulticast(int sock, uint16_t port, const std::string& group, bool announce);
    void handleDatagram(const char* data, size_t len, const std::string& fromIp);
    void queueRegister(const RegisterJob& job);
    void scheduleAnnouncements();
    void probeFavorites();

    // Sending
    void sendLoop();
    bool waitForPin(std::string& pin);
    void finishOutgoing(OutgoingState state, const std::string& message);

    mutable std::mutex mutex_;
    std::atomic<bool> stop_{false};
    bool started_ = false;
    bool firstRun_ = false;
    Settings settings_;
    std::string dataDir_;

    std::vector<Device> devices_;
    // Guards log_ and logFile_ only, so logging works whether or not mutex_ is held.
    mutable std::mutex logMutex_;
    std::deque<std::string> log_;
    // Open while the debug log setting is on.
    FILE* logFile_ = nullptr;
    void updateLogFile();

    // Server
    int listenFd_ = -1;
    std::atomic<bool> serverStop_{false};
    plat::Thread acceptThread_;
    std::vector<plat::Thread*> workers_;
    std::deque<int> pendingConns_;
    bool serverRunning_ = false;
    std::string serverError_;

    Incoming incoming_;
    int decision_ = 0;
    bool installChoice_ = false;
    bool trustChoice_ = false;
    std::string pairKey_;
    nsp::Storage storageChoice_ = nsp::Storage::SdCard;
    nsp::Installer* installer_ = nullptr;
    struct Peek {
        std::string ip, name;
        uint64_t size = 0;
        nsp::PackageInfo info;
    };
    std::deque<Peek> peeks_;
    // Content is decrypted one piece at a time.
    std::mutex peekMutex_;
    Share share_;
    std::string assetDir_;
    std::shared_ptr<TitleLookup> titles_;
    std::deque<ReceivedMessage> messages_;
    std::deque<std::string> notices_;

    // Discovery
    plat::Thread discoveryThread_;
    plat::Thread registerThread_;
    plat::Thread scanThread_;
    std::atomic<bool> scanning_{false};
    std::deque<RegisterJob> registerJobs_;
    std::vector<uint64_t> announceAt_;
    bool udpReplyPending_ = false;
    bool rebindDiscovery_ = false;
    bool multicastOk_ = false;
    std::string multicastError_;
    std::string localIp_;

    // Sending
    plat::Thread sendThread_;
    Outgoing outgoing_;
    std::atomic<bool> sendCancel_{false};
    std::string pin_;
    bool pinSubmitted_ = false;
};

} // namespace ls
