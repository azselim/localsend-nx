// Renders the UI on a desktop machine and saves screenshots of staged screens.
//
//   LSNX_DATA=/tmp/ui LSNX_BROWSE=/tmp/files build-host/localsend-ui <output-dir>

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <deque>
#include <png.h>
#include <sys/socket.h>
#include <functional>
#include <mutex>
#include <thread>
#include <unistd.h>

#include "app.hpp"
#include "core.hpp"
#include "http.hpp"
#include "json.hpp"
#include "nro.hpp"
#include "util.hpp"

namespace {

class HostServices : public ui::Services {
public:
    bool editText(const std::string& header, const std::string&, std::string& out, size_t, bool) override {
        printf("keyboard: %s\n", header.c_str());
        out = "Hello from the Switch";
        if (!answers.empty()) {
            out = answers.front();
            answers.pop_front();
        }
        return true;
    }
    nsp::Installer* packageInstaller() override { return &installer; }

    // Stands in for the Switch installer: stays at 40% until finish() is called.
    class FakeInstaller : public nsp::Installer {
    public:
        bool start(const std::string& path, nsp::Storage, bool allowDowngrade) override {
            status_ = nsp::InstallStatus();
            status_.state = nsp::InstallStatus::State::Running;
            status_.step = nsp::InstallStatus::Step::Copying;
            status_.total = 4200000000ull;
            status_.done = 1680000000ull;
            if (path.find("older") != std::string::npos && !allowDowngrade) {
                status_.state = nsp::InstallStatus::State::Failed;
                status_.newerInstalled = true;
                status_.installedVersion = 131072;
                status_.packageVersion = 65536;
            }
            return true;
        }
        nsp::InstallStatus status() const override {
            std::lock_guard<std::mutex> lock(mutex_);
            return status_;
        }
        void inspect(const std::string& path) override {
            info_ = nsp::PackageInfo();
            info_.path = path;
            info_.done = true;
            if (path.find("Sample Game") == std::string::npos) return;
            info_.title = "Sample Game";
            util::readFile("assets/icon.jpg", info_.icon);
            if (path.find("older") != std::string::npos) {
                info_.types = {nsp::MetaPatch};
                info_.version = 65536;
                info_.displayVersion = "1.1.0";
            } else {
                info_.types = {nsp::MetaApplication, nsp::MetaPatch, nsp::MetaAddOnContent};
                info_.displayVersion = "1.0.2";
            }
        }
        nsp::PackageInfo inspection() const override {
            std::lock_guard<std::mutex> lock(mutex_);
            return info_;
        }
        nsp::PackageInfo info_;
        void cancel() override {
            std::lock_guard<std::mutex> lock(mutex_);
            if (streaming_) {
                canceled_ = true;
                return;
            }
            status_.state = nsp::InstallStatus::State::Failed;
            status_.canceled = true;
        }
        nsp::PackageInfo describe(const std::string& name) override {
            nsp::PackageInfo info = nsp::Installer::describe(name);
            if (name.find("Sample Game") != std::string::npos) {
                info.title = "Sample Game";
                info.installedVersion = name.find("older") != std::string::npos ? "1.2.0" : "1.0.0";
                util::readFile("assets/icon.jpg", info.icon);
            }
            return info;
        }
        // Stands in for the system decrypting control data: "CONTROL:<title>" reads as that title.
        bool peek(const std::string& nca, uint64_t idHint, nsp::PackageInfo& out) override {
            if (!util::startsWith(nca, "CONTROL:")) return false;
            out.title = nca.substr(8);
            out.displayVersion = "1.4.0";
            out.titleId = 0x0500000000ABC000ull;
            util::readFile("assets/icon.jpg", out.icon);
            return true;
        }
        bool freeSpace(nsp::Storage storage, uint64_t& bytes) override {
            bytes = storage == nsp::Storage::SdCard ? 51900000000ull : 13000000000ull;
            return true;
        }
        void answer(bool replace) override {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!status_.askDowngrade) return;
            status_.askDowngrade = false;
            answer_ = replace ? 1 : -1;
        }

        // Reads the package with the real stream reader and pretends to install it.
        class FakeStream : public nsp::PackageStream {
        public:
            FakeStream(FakeInstaller& owner, const std::string& name, uint64_t size) : owner_(owner), name_(name), reader_(size, handler()) {}
            ~FakeStream() override {
                std::lock_guard<std::mutex> lock(owner_.mutex_);
                owner_.streaming_ = false;
                if (!finished_) owner_.status_.state = nsp::InstallStatus::State::Failed;
            }
            bool write(const char* data, size_t size) override {
                {
                    std::lock_guard<std::mutex> lock(owner_.mutex_);
                    if (owner_.answer_ < 0) error_ = "Kept the newer version that's installed";
                    else if (owner_.canceled_) error_ = "Canceled";
                }
                if (!error_.empty()) return false;
                if (!reader_.write(data, size)) {
                    if (error_.empty()) error_ = reader_.error();
                    return false;
                }
                return true;
            }
            bool finish() override {
                if (!reader_.complete()) {
                    error_ = "The package arrived incomplete. Try sending it again.";
                    return false;
                }
                while (true) {
                    std::lock_guard<std::mutex> lock(owner_.mutex_);
                    if (owner_.canceled_ || owner_.answer_ < 0) {
                        error_ = "Canceled";
                        return false;
                    }
                    if (!owner_.status_.askDowngrade) break;
                    owner_.mutex_.unlock();
                    plat::sleepMs(20);
                    owner_.mutex_.lock();
                }
                std::lock_guard<std::mutex> lock(owner_.mutex_);
                owner_.status_.state = nsp::InstallStatus::State::Done;
                owner_.status_.installed = 1;
                owner_.status_.title = "Sample Game";
                finished_ = true;
                return true;
            }
            std::string error() const override { return error_; }

        private:
            nsp::StreamReader::Handler handler() {
                nsp::StreamReader::Handler h;
                h.end = [this](const nsp::Entry& e) {
                    if (!util::endsWith(e.name, ".cnmt.nca")) return true;
                    std::lock_guard<std::mutex> lock(owner_.mutex_);
                    owner_.info_.title = "Sample Game";
                    owner_.info_.types = {nsp::MetaPatch};
                    owner_.info_.version = 196608;
                    owner_.info_.displayVersion = name_.find("older") != std::string::npos ? "1.1.0" : "1.3.0";
                    util::readFile("assets/icon.jpg", owner_.info_.icon);
                    owner_.status_.infoRevision++;
                    if (name_.find("older") != std::string::npos) {
                        owner_.status_.askDowngrade = true;
                        owner_.status_.installedVersion = 262144;
                        owner_.status_.packageVersion = 196608;
                    }
                    return true;
                };
                return h;
            }
            FakeInstaller& owner_;
            std::string name_;
            nsp::StreamReader reader_;
            std::string error_;
            bool finished_ = false;
        };
        std::unique_ptr<nsp::PackageStream> stream(const std::string& name, uint64_t size, nsp::Storage) override {
            std::lock_guard<std::mutex> lock(mutex_);
            if (streaming_) return nullptr;
            streaming_ = true;
            canceled_ = false;
            answer_ = 0;
            status_ = nsp::InstallStatus();
            status_.state = nsp::InstallStatus::State::Running;
            status_.streaming = true;
            status_.streamName = name;
            status_.total = size;
            info_ = nsp::PackageInfo();
            info_.path = name;
            return std::make_unique<FakeStream>(*this, name, size);
        }
        mutable std::mutex mutex_;
        bool streaming_ = false, canceled_ = false;
        int answer_ = 0;
        void finish() {
            status_.state = nsp::InstallStatus::State::Done;
            status_.done = status_.total;
            status_.installed = 1;
            status_.title = "Sample Game";
        }
        nsp::InstallStatus status_;
    } installer;

    std::deque<std::string> answers;
};

std::vector<uint32_t> g_pixels(ui::kScreenW * ui::kScreenH);

void savePng(const std::string& path) {
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    image.width = ui::kScreenW;
    image.height = ui::kScreenH;
    image.format = PNG_FORMAT_RGBA;
    if (!png_image_write_to_file(&image, path.c_str(), 0, g_pixels.data(), 0, nullptr)) {
        fprintf(stderr, "could not write %s\n", path.c_str());
    } else {
        printf("wrote %s\n", path.c_str());
    }
}

void frame(ui::App& app, const ui::Input& in = ui::Input()) {
    uint64_t now = plat::nowMs();
    app.update(in, now);
    ui::Canvas canvas(g_pixels.data(), ui::kScreenW, ui::kScreenH, ui::kScreenW);
    app.render(canvas);
}

void press(ui::App& app, uint32_t button) {
    ui::Input in;
    in.down = in.held = in.repeat = button;
    frame(app, in);
    frame(app);
}

void announce(uint16_t port, const std::string& alias, const char* model, const char* type, const std::string& fp, uint16_t devicePort) {
    json::Value v = json::Value::object();
    v.set("alias", alias);
    v.set("version", "2.2");
    v.set("deviceModel", model);
    v.set("deviceType", type);
    v.set("fingerprint", fp);
    v.set("port", int(devicePort));
    v.set("protocol", "https");
    v.set("announce", false);
    std::string payload = v.dump();
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(s, payload.data(), payload.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    close(s);
}

json::Value senderInfo() {
    json::Value info = json::Value::object();
    info.set("alias", "Adam's MacBook");
    info.set("version", "2.2");
    info.set("deviceModel", "macOS");
    info.set("deviceType", "desktop");
    info.set("fingerprint", "TESTFINGERPRINT");
    info.set("port", 53399);
    info.set("protocol", "http");
    return info;
}

} // namespace

// Draws the 256x256 home menu icon from the logo.
static int makeIcon(const std::string& out) {
    ui::Image logo;
    if (!logo.loadPng("romfs/logo.png")) return 1;
    std::vector<uint32_t> px(256 * 256);
    ui::Canvas c(px.data(), 256, 256, 256);
    c.clear(ui::rgb(0x0E1514));
    c.fillCircle(128, 128, 104, ui::rgb(0x1B2B29));
    c.drawImage(logo.scaled(176, 176), 40, 40);
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    image.width = 256;
    image.height = 256;
    image.format = PNG_FORMAT_RGBA;
    return png_image_write_to_file(&image, out.c_str(), 0, px.data(), 0, nullptr) ? 0 : 1;
}

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);
    if (argc > 2 && std::string(argv[1]) == "--icon") return makeIcon(argv[2]);
    std::string outDir = argc > 1 ? argv[1] : "build-host/screens";
    util::makeDirs(outDir);

    ls::Core core;
    std::string error;
    if (!core.start(&error)) {
        fprintf(stderr, "core start failed: %s\n", error.c_str());
        return 1;
    }
    ls::Settings s = core.settings();
    s.alias = "Mystic Pineapple";
    s.port = 53340;
    s.quickSave = ls::QuickSave::Off;
    s.encryption = false;
    s.discoverable = true;
    s.multicastGroup = "224.0.0.167";
    s.checkUpdates = getenv("LSNX_UPDATE_TEST") != nullptr;
    s.favorites.clear();
    ls::FavoriteDevice pixel;
    pixel.fingerprint = "BBBB";
    pixel.alias = "Pixel 8";
    pixel.ip = "127.0.0.1";
    s.favorites.push_back(pixel);
    ls::FavoriteDevice deck;
    deck.fingerprint = "EEEE";
    deck.alias = "Steam Deck";
    deck.ip = "192.168.86.41";
    deck.deviceModel = "Linux";
    deck.deviceType = "desktop";
    s.favorites.push_back(deck);
    core.applySettings(s);

    ui::Font font;
    font.addFaceFile("/System/Library/Fonts/HelveticaNeue.ttc", 0);
    font.addFaceFile("/System/Library/Fonts/Supplemental/Arial Unicode.ttf", 0);
    HostServices services;
    core.setPackageInstaller(&services.installer);
    ui::App app(core, font, services);
    if (!app.loadAssets("romfs")) fprintf(stderr, "logo not found\n");

    plat::sleepMs(2500);
    frame(app);
    savePng(outDir + "/1-receive.png");
    press(app, ui::BtnRight);
    press(app, ui::BtnUp);
    savePng(outDir + "/1b-receive-focus.png");
    press(app, ui::BtnB);

    // LSNX_UPDATE_TEST=1 LSNX_VERSION=0.1.0 checks GitHub for a newer release and downloads it.
    if (getenv("LSNX_UPDATE_TEST")) {
        auto waitFor = [&](ls::Updater::State state) {
            for (int i = 0; i < 600 && app.updateStatus().state != state && app.updateStatus().state != ls::Updater::State::Failed; i++) {
                frame(app);
                plat::sleepMs(50);
            }
            const auto& st = app.updateStatus();
            printf("update: state %d, latest %s, %llu/%llu bytes %s\n", int(st.state), st.latest.c_str(), (unsigned long long)st.done,
                   (unsigned long long)st.total, st.error.c_str());
        };
        waitFor(ls::Updater::State::Available);
        frame(app);
        savePng(outDir + "/1c-update-notice.png");
        app.setTab(ui::App::Tab::Settings);
        press(app, ui::BtnRight);
        for (int i = 0; i < 20; i++) press(app, ui::BtnDown);
        for (int i = 0; i < 5; i++) press(app, ui::BtnUp);
        savePng(outDir + "/1d-update-setting.png");
        press(app, ui::BtnA);
        waitFor(ls::Updater::State::Downloaded);
        frame(app);
        savePng(outDir + "/1e-update-prompt.png");
        press(app, ui::BtnB);
        press(app, ui::BtnLeft);
        app.setTab(ui::App::Tab::Receive);
    }

    // Fake nearby devices.
    announce(53340, "Adam's MacBook", "macOS", "desktop", "AAAA", 53317);
    announce(53340, "Pixel 8", "Google", "mobile", "BBBB", 53317);
    announce(53340, "Living Room PC", "Windows", "desktop", "CCCC", 53317);
    announce(53340, "nas", "Linux", "server", "DDDD", 53317);
    plat::sleepMs(300);
    app.setTab(ui::App::Tab::Send);
    frame(app);
    savePng(outDir + "/2-send-empty-selection.png");

    ls::SendItem file;
    file.path = util::joinPath(getenv("LSNX_BROWSE") ? getenv("LSNX_BROWSE") : "/tmp", "big.bin");
    app.addSelection(file);
    ls::SendItem text;
    text.isText = true;
    text.text = "Check out this screenshot!";
    app.addSelection(text);
    press(app, ui::BtnRight);
    press(app, ui::BtnDown);
    press(app, ui::BtnDown);
    savePng(outDir + "/3-send-with-selection.png");

    app.openBrowser(getenv("LSNX_BROWSE") ? getenv("LSNX_BROWSE") : "/tmp");
    press(app, ui::BtnDown);
    for (int i = 0; i < 10; i++) {
        frame(app);
        plat::sleepMs(20);
    }
    savePng(outDir + "/4-browser.png");
    press(app, ui::BtnPlus);

    app.openBrowser(getenv("LSNX_BROWSE") ? getenv("LSNX_BROWSE") : "/tmp", ui::App::BrowserMode::Folders);
    press(app, ui::BtnY);
    frame(app);
    savePng(outDir + "/4b-browser-folders.png");
    press(app, ui::BtnPlus);

    app.openBrowser(getenv("LSNX_BROWSE") ? getenv("LSNX_BROWSE") : "/tmp", ui::App::BrowserMode::SaveFolder);
    press(app, ui::BtnDown);
    frame(app);
    savePng(outDir + "/4c-save-folder.png");
    press(app, ui::BtnPlus);

    if (getenv("LSNX_ALBUM")) {
        app.openAlbum();
        for (int i = 0; i < 30; i++) {
            frame(app);
            plat::sleepMs(20);
        }
        press(app, ui::BtnA);
        press(app, ui::BtnDown);
        press(app, ui::BtnRight);
        press(app, ui::BtnY);
        for (int i = 0; i < 10; i++) {
            frame(app);
            plat::sleepMs(20);
        }
        savePng(outDir + "/4d-album.png");
        press(app, ui::BtnPlus);
    }

    app.setTab(ui::App::Tab::Settings);
    press(app, ui::BtnDown);
    press(app, ui::BtnLeft);
    savePng(outDir + "/5-settings.png");
    press(app, ui::BtnRight);
    for (int i = 0; i < 14; i++) press(app, ui::BtnDown);
    press(app, ui::BtnA);
    savePng(outDir + "/5c-log.png");
    press(app, ui::BtnB);
    press(app, ui::BtnUp);
    press(app, ui::BtnUp);
    press(app, ui::BtnA);
    savePng(outDir + "/5b-troubleshoot.png");
    press(app, ui::BtnA);
    press(app, ui::BtnLeft);

    if (const char* addr = getenv("LSNX_ADD_IP")) {
        app.setTab(ui::App::Tab::Send);
        press(app, ui::BtnRight);
        services.answers.push_back(addr);
        press(app, ui::BtnMinus);
        for (int i = 0; i < 40; i++) {
            frame(app);
            plat::sleepMs(50);
        }
        savePng(outDir + "/3b-added-by-ip.png");
        press(app, ui::BtnLeft);
    }

    // LSNX_MULTI=<ip:port>,<ip:port> adds two receivers, marks both and sends to them in turn.
    if (const char* multi = getenv("LSNX_MULTI")) {
        app.setTab(ui::App::Tab::Send);
        press(app, ui::BtnRight);
        for (const auto& addr : util::split(multi, ',')) {
            services.answers.push_back(addr);
            press(app, ui::BtnMinus);
        }
        for (int i = 0; i < 40; i++) {
            frame(app);
            plat::sleepMs(50);
        }
        for (int i = 0; i < 20; i++) press(app, ui::BtnDown);
        press(app, ui::BtnY);
        press(app, ui::BtnUp);
        press(app, ui::BtnY);
        savePng(outDir + "/3c-marked.png");
        press(app, ui::BtnA);
        bool shot = false;
        for (int i = 0; i < 200; i++) {
            frame(app);
            plat::sleepMs(50);
            if (!shot && i == 50) {
                savePng(outDir + "/3d-multi-send.png");
                shot = true;
            }
        }
        savePng(outDir + "/3e-multi-done.png");
        press(app, ui::BtnA);
        press(app, ui::BtnLeft);
    }

    // Incoming text message.
    {
        json::Value payload = json::Value::object();
        payload.set("info", senderInfo());
        json::Value files = json::Value::object();
        json::Value f = json::Value::object();
        f.set("id", "m1");
        f.set("fileName", "m1.txt");
        f.set("size", 60);
        f.set("fileType", "text/plain");
        f.set("preview", "Here is the Wi-Fi password for the guest network: correct-horse-battery-staple");
        files.set("m1", f);
        payload.set("files", files);
        http::ClientRequest req;
        req.host = "127.0.0.1";
        req.port = 53340;
        req.target = ls::kApiPrepareUpload;
        req.body = payload.dump();
        req.contentType = "application/json";
        http::send(req);
        plat::sleepMs(100);
        frame(app);
        savePng(outDir + "/6-message.png");
        press(app, ui::BtnA);
    }

    // A browser asks to send a file over 4 GB.
    {
        json::Value info;
        json::parse("{\"alias\":\"Web browser\",\"version\":\"2.1\",\"deviceModel\":\"MacIntel\",\"deviceType\":\"web\","
                    "\"fingerprint\":\"mj3x9k2l\",\"port\":0,\"protocol\":\"http\",\"download\":false}",
                    info);
        json::Value payload = json::Value::object();
        payload.set("info", info);
        json::Value files = json::Value::object();
        json::Value f = json::Value::object();
        f.set("id", "w1");
        f.set("fileName", "bigtest-5gb.bin");
        f.set("size", 5368709120ull);
        f.set("fileType", "application/octet-stream");
        files.set("w1", f);
        payload.set("files", files);
        std::thread t([&] {
            http::ClientRequest req;
            req.host = "127.0.0.1";
            req.port = 53340;
            req.target = ls::kApiPrepareUpload;
            req.body = payload.dump();
            req.contentType = "application/json";
            req.responseTimeoutMs = -1;
            http::send(req);
        });
        for (int i = 0; i < 100 && core.incoming().state != ls::IncomingState::Pending; i++) plat::sleepMs(20);
        int64_t start = plat::nowMs();
        frame(app);
        printf("browser request for 5 GB drawn in %lld ms\n", (long long)(plat::nowMs() - start));
        savePng(outDir + "/19-browser-request.png");
        press(app, ui::BtnLeft);
        press(app, ui::BtnA);
        t.join();
        frame(app);
    }

    // The browser page previews two badly named packages: one's control data reads, the other only has a ticket.
    {
        auto peekReq = [](const std::string& query, const std::string& body) {
            http::ClientRequest req;
            req.host = "127.0.0.1";
            req.port = 53340;
            req.target = std::string(ls::kApiPeek) + query;
            req.body = body;
            req.contentType = "application/octet-stream";
            return http::send(req);
        };
        http::ClientResponse miss = peekReq("?name=forwarder.nsp&size=3355443", "not control data");
        http::ClientResponse hit = peekReq("?name=forwarder.nsp&size=3355443", "CONTROL:Pocket Synth");
        peekReq("?name=game.nsp&size=1992294&titleId=0100ABCD00000000", "");
        printf("peek found control data: %s\n",
               miss.body.find("false") != std::string::npos && hit.body.find("true") != std::string::npos ? "ok" : "FAILED");
        json::Value payload = json::Value::object();
        payload.set("info", senderInfo());
        json::Value files = json::Value::object();
        const char* names[] = {"forwarder.nsp", "game.nsp"};
        uint64_t sizes[] = {3355443ull, 1992294ull};
        for (int i = 0; i < 2; i++) {
            json::Value f = json::Value::object();
            f.set("id", util::format("k%d", i));
            f.set("fileName", names[i]);
            f.set("size", (unsigned long long)sizes[i]);
            f.set("fileType", "application/octet-stream");
            files.set(util::format("k%d", i), f);
        }
        payload.set("files", files);
        std::thread t([&] {
            http::ClientRequest req;
            req.host = "127.0.0.1";
            req.port = 53340;
            req.target = ls::kApiPrepareUpload;
            req.body = payload.dump();
            req.contentType = "application/json";
            req.responseTimeoutMs = -1;
            http::send(req);
        });
        for (int i = 0; i < 100 && core.incoming().state != ls::IncomingState::Pending; i++) plat::sleepMs(20);
        for (int i = 0; i < 30; i++) {
            plat::sleepMs(100);
            frame(app);
        }
        savePng(outDir + "/21-peeked-packages.png");
        press(app, ui::BtnB);
        t.join();
        frame(app);
    }

    // Two made-up homebrew forwarders, for screenshots that show no real titles.
    {
        json::Value payload = json::Value::object();
        payload.set("info", senderInfo());
        json::Value files = json::Value::object();
        const char* names[] = {"PocketSynth-forwarder.nsp", "tilenotes_forwarder.nsp"};
        uint64_t sizes[] = {3355443ull, 1992294ull};
        for (int i = 0; i < 2; i++) {
            json::Value f = json::Value::object();
            f.set("id", util::format("p%d", i));
            f.set("fileName", names[i]);
            f.set("size", (unsigned long long)sizes[i]);
            f.set("fileType", "application/octet-stream");
            files.set(util::format("p%d", i), f);
        }
        payload.set("files", files);
        std::thread t([&] {
            http::ClientRequest req;
            req.host = "127.0.0.1";
            req.port = 53340;
            req.target = ls::kApiPrepareUpload;
            req.body = payload.dump();
            req.contentType = "application/json";
            req.responseTimeoutMs = -1;
            http::send(req);
        });
        for (int i = 0; i < 100 && core.incoming().state != ls::IncomingState::Pending; i++) plat::sleepMs(20);
        // Lets earlier toasts fade and the online lookup of the unknown package finish.
        for (int i = 0; i < 50; i++) {
            plat::sleepMs(100);
            frame(app);
        }
        savePng(outDir + "/20-demo-packages.png");
        press(app, ui::BtnB);
        t.join();
        frame(app);
    }

    // The browser page already chose where games install, so the Switch only asks Accept or Decline.
    {
        json::Value payload = json::Value::object();
        json::Value info = senderInfo();
        info.set("alias", "Web browser");
        info.set("deviceType", "web");
        info.set("deviceModel", "MacIntel");
        payload.set("info", info);
        json::Value files = json::Value::object();
        const char* names[] = {"Mario Kart 8 Deluxe [0100152000022800][v1966080].nsp", "notes.txt"};
        uint64_t sizes[] = {1992294ull, 4096ull};
        for (int i = 0; i < 2; i++) {
            json::Value f = json::Value::object();
            f.set("id", util::format("b%d", i));
            f.set("fileName", names[i]);
            f.set("size", (unsigned long long)sizes[i]);
            f.set("fileType", i ? "text/plain" : "application/octet-stream");
            files.set(util::format("b%d", i), f);
        }
        payload.set("files", files);
        std::thread t([&] {
            http::ClientRequest req;
            req.host = "127.0.0.1";
            req.port = 53340;
            req.target = std::string(ls::kApiPrepareUpload) + "?install=sd&browser=1";
            req.body = payload.dump();
            req.contentType = "application/json";
            req.responseTimeoutMs = -1;
            http::send(req);
        });
        for (int i = 0; i < 100 && core.incoming().state != ls::IncomingState::Pending; i++) plat::sleepMs(20);
        for (int i = 0; i < 30; i++) {
            plat::sleepMs(100);
            frame(app);
        }
        printf("browser chose the storage: %s\n", core.incoming().packageChoice == ls::PackageChoice::InstallSdCard ? "ok" : "FAILED");
        printf("a browser can be trusted: %s\n", core.incoming().canTrust ? "ok" : "FAILED");
        press(app, ui::BtnRight);
        savePng(outDir + "/22-browser-chose-storage.png");
        press(app, ui::BtnB);
        t.join();
        frame(app);
    }

    // Incoming file request, then a slow upload to capture progress.
    std::atomic<bool> uploadStop{false};
    std::thread sender([&] {
        json::Value payload = json::Value::object();
        payload.set("info", senderInfo());
        json::Value files = json::Value::object();
        const char* names[] = {"IMG_2041.jpg", "IMG_2042.jpg", "Vacation video.mp4", "notes.txt", "Project report.pdf", "song.mp3"};
        uint64_t sizes[] = {3200000, 2900000, 48000000, 1200, 840000, 6100000};
        for (int i = 0; i < 6; i++) {
            json::Value f = json::Value::object();
            f.set("id", util::format("f%d", i));
            f.set("fileName", names[i]);
            f.set("size", (unsigned long long)sizes[i]);
            f.set("fileType", util::mimeType(names[i]));
            files.set(util::format("f%d", i), f);
        }
        payload.set("files", files);
        http::ClientRequest req;
        req.host = "127.0.0.1";
        req.port = 53340;
        req.target = ls::kApiPrepareUpload;
        req.body = payload.dump();
        req.contentType = "application/json";
        req.responseTimeoutMs = -1;
        req.cancel = &uploadStop;
        http::ClientResponse res = http::send(req);
        json::Value v;
        if (!json::parse(res.body, v)) return;
        for (int i = 0; i < 3 && !uploadStop; i++) {
            std::string id = util::format("f%d", i);
            http::ClientRequest up;
            up.host = "127.0.0.1";
            up.port = 53340;
            up.target = std::string(ls::kApiUpload) +
                        http::buildQuery({{"sessionId", v["sessionId"].asString()}, {"fileId", id}, {"token", v["files"][id].asString()}});
            up.streamSize = sizes[i];
            uint64_t sent = 0;
            up.streamRead = [&](void* buf, size_t len) -> long {
                if (uploadStop) return -1;
                if (i == 2) plat::sleepMs(5);
                size_t n = std::min<uint64_t>(len, sizes[i] - sent);
                memset(buf, 'x', n);
                sent += n;
                return long(n);
            };
            up.cancel = &uploadStop;
            http::send(up);
        }
    });
    plat::sleepMs(300);
    frame(app);
    savePng(outDir + "/7-incoming-request.png");
    press(app, ui::BtnA);
    plat::sleepMs(1500);
    frame(app);
    savePng(outDir + "/8-receiving.png");
    uploadStop = true;
    sender.join();
    core.cancelIncoming();
    frame(app);
    press(app, ui::BtnA);

    // Receiving a .nro offers to update LocalSend NX, install a new app, or update an installed one.
    std::string nroData;
    if (util::readFile("localsend-nx.nro", nroData)) {
        ls::Settings qs = core.settings();
        qs.quickSave = ls::QuickSave::On;
        core.applySettings(qs);
        auto upload = [](const std::string& name, const std::string& data) {
            json::Value payload = json::Value::object();
            payload.set("info", senderInfo());
            json::Value files = json::Value::object();
            json::Value f = json::Value::object();
            f.set("id", "nro");
            f.set("fileName", name);
            f.set("size", (unsigned long long)data.size());
            f.set("fileType", "application/octet-stream");
            files.set("nro", f);
            payload.set("files", files);
            http::ClientRequest req;
            req.host = "127.0.0.1";
            req.port = 53340;
            req.target = ls::kApiPrepareUpload;
            req.body = payload.dump();
            req.contentType = "application/json";
            req.responseTimeoutMs = -1;
            json::Value v;
            if (json::parse(http::send(req).body, v)) {
                http::ClientRequest up;
                up.host = "127.0.0.1";
                up.port = 53340;
                up.target = std::string(ls::kApiUpload) +
                            http::buildQuery({{"sessionId", v["sessionId"].asString()}, {"fileId", "nro"}, {"token", v["files"]["nro"].asString()}});
                up.body = data;
                http::send(up);
            }
        };
        auto sendNro = [&](const std::string& name, const std::string& data) {
            upload(name, data);
            plat::sleepMs(200);
            frame(app);
        };
        // Quick save asks about packages; saving one and opening it from History offers to install it.
        auto saveNsp = [&](const std::string& name, const std::string& data, const std::string& shot) {
            std::thread t([&] { upload(name, data); });
            for (int i = 0; i < 100 && core.incoming().state != ls::IncomingState::Pending; i++) plat::sleepMs(20);
            frame(app);
            if (!shot.empty()) savePng(outDir + "/" + shot);
            press(app, ui::BtnB);
            t.join();
            frame(app);
            press(app, ui::BtnA);
            press(app, ui::BtnB);
            press(app, ui::BtnUp);
            press(app, ui::BtnUp);
            press(app, ui::BtnX);
            press(app, ui::BtnA);
            plat::sleepMs(200);
            frame(app);
        };
        // Rewrites the NACP title, author and version of the LocalSend NX build.
        auto withNacp = [&](const std::string& title, const std::string& author, const std::string& version) {
            std::string d = nroData;
            auto le32 = [&](size_t o) { return uint32_t(uint8_t(d[o])) | uint32_t(uint8_t(d[o + 1])) << 8 | uint32_t(uint8_t(d[o + 2])) << 16 | uint32_t(uint8_t(d[o + 3])) << 24; };
            size_t nacp = le32(0x18) + le32(le32(0x18) + 0x18);
            auto put = [&](size_t o, size_t len, const std::string& v) {
                std::fill(d.begin() + long(o), d.begin() + long(o + len), '\0');
                std::copy(v.begin(), v.end(), d.begin() + long(o));
            };
            put(nacp, 0x200, title);
            put(nacp + 0x200, 0x100, author);
            put(nacp + 0x3060, 0x10, version);
            return d;
        };

        sendNro("localsend-nx.nro", nroData);
        savePng(outDir + "/10-update.png");
        press(app, ui::BtnB);
        press(app, ui::BtnA);

        std::string installed = util::joinPath(util::joinPath(plat::homebrewDir(), "Sample App"), "Sample App.nro");
        sendNro("sample.nro", withNacp("Sample App", "someone", "1.0.0"));
        savePng(outDir + "/10b-install-app.png");
        press(app, ui::BtnA);
        press(app, ui::BtnA);
        nro::Info info;
        printf("installed app: %s\n", nro::readInfo(installed, info) && info.version == "1.0.0" ? "ok" : "MISSING");

        sendNro("sample.nro", withNacp("Sample App", "someone", "1.2.0"));
        savePng(outDir + "/10c-update-app.png");
        press(app, ui::BtnA);
        press(app, ui::BtnA);
        printf("updated app: %s\n", nro::readInfo(installed, info) && info.version == "1.2.0" ? "ok" : "MISSING");

        // A saved .nsp can be installed from History.
        saveNsp("Sample Game [0100ABCD00000000][v0].nsp", std::string(250000, 'n'), "18-quick-save-package.png");
        printf("quick save asked about the package: %s\n", util::endsWith(core.incoming().files.empty() ? "" : core.incoming().files[0].path, ".nsp") ? "ok" : "FAILED");
        frame(app);
        savePng(outDir + "/14-package-prompt.png");
        press(app, ui::BtnA);
        plat::sleepMs(1100);
        frame(app);
        savePng(outDir + "/14b-package-installing.png");
        services.installer.finish();
        frame(app);
        savePng(outDir + "/14c-package-installed.png");
        saveNsp("Sample Game older [v65536].nsp", std::string(250000, 'n'), "");
        frame(app);
        press(app, ui::BtnLeft);
        press(app, ui::BtnA);
        savePng(outDir + "/14d-package-system-older.png");
        press(app, ui::BtnB);
        saveNsp("Broken.nsp", std::string(1000, 'n'), "");
        press(app, ui::BtnA);
        services.installer.status_.state = nsp::InstallStatus::State::Failed;
        services.installer.status_.error = "The console didn't accept the package's ticket. Signature patches may be missing (0x1234a05)";
        frame(app);
        savePng(outDir + "/14e-package-failed.png");
        press(app, ui::BtnA);
        press(app, ui::BtnB);
        qs.quickSave = ls::QuickSave::Off;
        core.applySettings(qs);
    }

    // Packages installed as they arrive. Builds a small but well-formed package and uploads it slowly.
    {
        auto put = [](std::string& b, size_t at, uint64_t v, int bytes) {
            for (int i = 0; i < bytes; i++) b[at + size_t(i)] = char(v >> (8 * i));
        };
        auto package = [&](uint64_t programSize) {
            std::vector<std::pair<std::string, std::string>> files = {
                {"0123456789abcdef0123456789abcdef.cnmt.nca", std::string(4096, 'm')},
                {"00112233445566778899aabbccddeeff.nca", std::string(size_t(programSize), 'p')},
                {"0100abcd000008000000000000000004.tik", std::string(0x2C0, 't')},
                {"0100abcd000008000000000000000004.cert", std::string(0x700, 'c')}};
            std::string names;
            std::vector<uint32_t> nameAt;
            for (const auto& f : files) {
                nameAt.push_back(uint32_t(names.size()));
                names += f.first + '\0';
            }
            std::string out(16 + files.size() * 0x18, '\0');
            memcpy(out.data(), "PFS0", 4);
            put(out, 4, files.size(), 4);
            put(out, 8, names.size(), 4);
            uint64_t offset = 0;
            for (size_t i = 0; i < files.size(); i++) {
                put(out, 16 + i * 0x18, offset, 8);
                put(out, 16 + i * 0x18 + 8, files[i].second.size(), 8);
                put(out, 16 + i * 0x18 + 16, nameAt[i], 4);
                offset += files[i].second.size();
            }
            out += names;
            for (const auto& f : files) out += f.second;
            return out;
        };
        struct Upload {
            std::string name, data, type;
        };
        std::atomic<bool> stop{false};
        // Asks to send `files`, then uploads them in order; uploads slow down by `delayMs` per piece.
        auto sendFiles = [&](std::vector<Upload> files, int delayMs) {
            return std::thread([&stop, files, delayMs] {
                json::Value payload = json::Value::object();
                payload.set("info", senderInfo());
                json::Value list = json::Value::object();
                for (size_t i = 0; i < files.size(); i++) {
                    json::Value f = json::Value::object();
                    f.set("id", util::format("p%zu", i));
                    f.set("fileName", files[i].name);
                    f.set("size", (unsigned long long)files[i].data.size());
                    f.set("fileType", files[i].type);
                    list.set(util::format("p%zu", i), f);
                }
                payload.set("files", list);
                http::ClientRequest req;
                req.host = "127.0.0.1";
                req.port = 53340;
                req.target = ls::kApiPrepareUpload;
                req.body = payload.dump();
                req.contentType = "application/json";
                req.responseTimeoutMs = -1;
                req.cancel = &stop;
                json::Value v;
                if (!json::parse(http::send(req).body, v)) return;
                for (size_t i = 0; i < files.size() && !stop; i++) {
                    std::string id = util::format("p%zu", i);
                    http::ClientRequest up;
                    up.host = "127.0.0.1";
                    up.port = 53340;
                    up.target = std::string(ls::kApiUpload) +
                                http::buildQuery({{"sessionId", v["sessionId"].asString()}, {"fileId", id}, {"token", v["files"][id].asString()}});
                    const std::string& data = files[i].data;
                    up.streamSize = data.size();
                    size_t sent = 0;
                    up.streamRead = [&](void* buf, size_t len) -> long {
                        if (stop) return -1;
                        if (delayMs) plat::sleepMs(delayMs);
                        size_t n = std::min<size_t>(std::min<size_t>(len, 256 * 1024), data.size() - sent);
                        memcpy(buf, data.data() + sent, n);
                        sent += n;
                        return long(n);
                    };
                    up.cancel = &stop;
                    up.responseTimeoutMs = -1;
                    http::ClientResponse res = http::send(up);
                    printf("upload %s: %d %s\n", files[i].name.c_str(), res.status, res.body.c_str());
                }
            });
        };
        auto waitUntil = [&](const std::function<bool()>& done, int ms) {
            for (int i = 0; i < ms / 20 && !done(); i++) {
                frame(app);
                plat::sleepMs(20);
            }
            frame(app);
        };
        auto fileState = [&](size_t i) {
            ls::Incoming in = core.incoming();
            return i < in.files.size() ? in.files[i].state : ls::FileState::Queued;
        };

        // Only a package: the request itself asks where to install it.
        std::string update = package(24 * 1024 * 1024);
        std::thread t = sendFiles({{"Sample Game [0100ABCD00000800][v196608].nsp", update, "application/octet-stream"}}, 60);
        waitUntil([&] { return core.incoming().state == ls::IncomingState::Pending; }, 3000);
        savePng(outDir + "/15-package-request.png");
        press(app, ui::BtnUp);
        press(app, ui::BtnRight);
        savePng(outDir + "/15b-package-request-storage.png");
        press(app, ui::BtnLeft);
        press(app, ui::BtnDown);
        press(app, ui::BtnA);
        waitUntil([&] {
            ls::Incoming in = core.incoming();
            return !in.files.empty() && in.files[0].transferred > update.size() / 3;
        }, 8000);
        savePng(outDir + "/15c-package-streaming.png");
        waitUntil([&] { return core.incoming().state == ls::IncomingState::Finished; }, 20000);
        savePng(outDir + "/15d-package-streamed.png");
        t.join();
        printf("streamed install: %s\n", fileState(0) == ls::FileState::Done && core.incoming().files[0].install ? "ok" : "FAILED");
        press(app, ui::BtnA);

        // A package with other files: the usual request first, then the package question without Decline.
        std::string photo(900000, 'j');
        t = sendFiles({{"IMG_2101.jpg", photo, "image/jpeg"},
                       {"Sample Game [0100ABCD00000800][v196608].nsp", package(2 * 1024 * 1024), "application/octet-stream"}},
                      0);
        waitUntil([&] { return core.incoming().state == ls::IncomingState::Pending; }, 3000);
        savePng(outDir + "/16-mixed-request.png");
        press(app, ui::BtnA);
        savePng(outDir + "/16b-mixed-package-choice.png");
        press(app, ui::BtnB);
        press(app, ui::BtnA);
        press(app, ui::BtnLeft);
        press(app, ui::BtnA);
        waitUntil([&] { return core.incoming().state == ls::IncomingState::Finished; }, 10000);
        savePng(outDir + "/16c-mixed-saved.png");
        t.join();
        {
            ls::Incoming in = core.incoming();
            bool saved = in.files.size() == 2 && !in.files[1].install && util::endsWith(in.files[1].path, ".nsp");
            printf("mixed request saved the package: %s\n", saved ? "ok" : "FAILED");
        }
        press(app, ui::BtnA);

        // An older version than what's installed asks while it arrives.
        std::string older = package(16 * 1024 * 1024);
        t = sendFiles({{"Sample Game older [0100ABCD00000800][v196608].nsp", older, "application/octet-stream"}}, 40);
        waitUntil([&] { return core.incoming().state == ls::IncomingState::Pending; }, 3000);
        press(app, ui::BtnA);
        waitUntil([&] { return services.installer.status().askDowngrade; }, 8000);
        savePng(outDir + "/17-package-downgrade-question.png");
        press(app, ui::BtnA);  // Cancel is focused
        waitUntil([&] { return core.incoming().state != ls::IncomingState::Receiving; }, 10000);
        savePng(outDir + "/17b-package-downgrade-declined.png");
        t.join();
        printf("declined downgrade: %s\n", fileState(0) == ls::FileState::Failed ? "ok" : "FAILED");
        press(app, ui::BtnA);
    }

    // Share via link, with a browser asking to download.
    {
        std::vector<ls::SendItem> shareItems = {file, text};
        core.startShare(shareItems, &error);
        frame(app);
        savePng(outDir + "/12-share.png");
        plat::Thread visitor;
        visitor.start([] {
            http::ClientRequest req;
            req.host = "127.0.0.1";
            req.port = 53340;
            req.target = ls::kApiPrepareDownload;
            req.responseTimeoutMs = 10000;
            http::send(req);
        });
        plat::sleepMs(300);
        frame(app);
        savePng(outDir + "/12b-share-visitor.png");
        press(app, ui::BtnA);
        visitor.join();
        frame(app);
        savePng(outDir + "/12c-share-allowed.png");
        press(app, ui::BtnB);
        app.setTab(ui::App::Tab::Receive);
        press(app, ui::BtnMinus);
        savePng(outDir + "/13-web-receive.png");
        press(app, ui::BtnB);
    }

    app.setTab(ui::App::Tab::Receive);
    press(app, ui::BtnX);
    press(app, ui::BtnDown);
    savePng(outDir + "/11-history.png");
    press(app, ui::BtnB);

    // Sending to a device that never answers shows the waiting state.
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53341);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    listen(listener, 4);
    ls::Device target;
    target.ip = "127.0.0.1";
    target.info.alias = "Adam's MacBook";
    target.info.deviceType = ls::DeviceType::Desktop;
    target.info.port = 53341;
    target.info.https = false;
    std::vector<ls::SendItem> items = {file};
    core.startSend(target, items, &error);
    plat::sleepMs(400);
    frame(app);
    savePng(outDir + "/9-send-waiting.png");
    core.cancelSend();
    close(listener);

    // The first launch after an update shows what's new in it, and only that once.
    {
        ls::Settings st = core.settings();
        st.lastVersion = "0.3.1";
        core.applySettings(st);
        setenv("LSNX_VERSION", "0.4.0", 1);
        ui::App updated(core, font, services);
        updated.loadAssets("romfs");
        frame(updated);
        savePng(outDir + "/24-whats-new.png");
        press(updated, ui::BtnA);
        printf("what's new is shown once: %s\n", core.settings().lastVersion == "0.4.0" ? "ok" : "FAILED");
        ui::App again(core, font, services);
        again.loadAssets("romfs");
        frame(again);
        savePng(outDir + "/24b-after-whats-new.png");
        unsetenv("LSNX_VERSION");
    }

    // Trusted browsers can be seen and forgotten one at a time.
    {
        ls::Settings st = core.settings();
        int64_t now = int64_t(time(nullptr));
        const char* names[] = {"Chrome on Mac", "Safari on iPhone", "Edge on Windows"};
        int64_t added[] = {now - 2 * 86400, now - 5 * 86400, now - 17 * 86400};
        int64_t used[] = {now - 600, now - 3 * 86400, 0};
        st.trustedBrowsers.clear();
        for (int i = 0; i < 3; i++) {
            ls::TrustedBrowser b;
            b.hash = std::string(64, char('a' + i));
            b.name = names[i];
            b.added = added[i];
            b.lastUsed = used[i];
            st.trustedBrowsers.push_back(b);
        }
        core.applySettings(st);
        ui::App trusted(core, font, services);
        trusted.loadAssets("romfs");
        trusted.setTab(ui::App::Tab::Settings);
        press(trusted, ui::BtnRight);
        for (int i = 0; i < 3; i++) press(trusted, ui::BtnDown);
        savePng(outDir + "/25-trusted-row.png");
        press(trusted, ui::BtnA);
        savePng(outDir + "/25b-trusted-browsers.png");
        press(trusted, ui::BtnA);
        savePng(outDir + "/25c-trusted-forget.png");
        press(trusted, ui::BtnA);
        frame(trusted);
        savePng(outDir + "/25d-trusted-forgotten.png");
        std::vector<ls::TrustedBrowser> left = core.settings().trustedBrowsers;
        printf("forgets one trusted browser: %s\n", left.size() == 2 && left[0].name == "Safari on iPhone" ? "ok" : "FAILED");
    }

    core.stop();
    return 0;
}
