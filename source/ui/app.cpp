#include "app.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cstdlib>
#include <dirent.h>
#include <sys/stat.h>

#include "nro.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

#ifdef __SWITCH__
static const char* kBrowseRoot = "sdmc:/";
static const char* kAlbumPath = "sdmc:/Nintendo/Album";
#else
static std::string hostBrowseRoot() {
    const char* root = getenv("LSNX_BROWSE");
    return root ? root : "/";
}
static const std::string kBrowseRootStr = hostBrowseRoot();
static const char* kBrowseRoot = kBrowseRootStr.c_str();
static const char* kAlbumPath = kBrowseRoot;
#endif

static uint32_t buttonMask(char b) {
    switch (b) {
        case 'A': return BtnA;
        case 'B': return BtnB;
        case 'X': return BtnX;
        case 'Y': return BtnY;
        case '+': return BtnPlus;
        case '-': return BtnMinus;
        default: return 0;
    }
}

void App::ListView::layout(int n, int rh, int vh) {
    count = n;
    rowH = std::max(1, rh);
    viewH = vh;
    if (focus >= count) focus = std::max(0, count - 1);
    if (focus < 0) focus = 0;
    scroll = std::max(0, std::min(scroll, maxScroll()));
}

int App::ListView::maxScroll() const {
    return std::max(0, count * rowH - viewH);
}

void App::ListView::move(int delta) {
    if (count <= 0) return;
    focus = std::max(0, std::min(count - 1, focus + delta));
    reveal();
}

void App::ListView::reveal() {
    if (viewH <= 0) return;
    if (focus * rowH < scroll) scroll = focus * rowH;
    if ((focus + 1) * rowH > scroll + viewH) scroll = (focus + 1) * rowH - viewH;
    scroll = std::max(0, std::min(scroll, maxScroll()));
}

App::App(ls::Core& core, Font& font, Services& services) : core_(core), font_(font), services_(services) {
    lastBrowserPath_ = kBrowseRoot;
}

bool App::loadAssets(const std::string& dir) {
    initLanguages(dir);
    setLanguage(core_.settings().language);
    std::string version = APP_VERSION_STRING;
#ifndef __SWITCH__
    if (const char* v = getenv("LSNX_VERSION")) version = v;
#endif
    version_ = version;
    loadWhatsNew(dir);
    updater_ = std::make_unique<ls::Updater>("azselim/localsend-nx", "localsend-nx.nro", version, util::joinPath(dir, "cacert.pem"),
                                             util::joinPath(plat::dataDir(), "update"));
    titles_ = std::make_shared<ls::TitleLookup>(util::joinPath(dir, "cacert.pem"), util::joinPath(plat::dataDir(), "titles"));
    core_.setTitleLookup(titles_);
    if (!logo_.loadPng(util::joinPath(dir, "logo.png"))) return false;
    core_.setAssetDir(dir);
    // The official app tints the logo with its accent color in dark mode.
    uint32_t tint = uint32_t(theme::primary.r) | uint32_t(theme::primary.g) << 8 | uint32_t(theme::primary.b) << 16;
    for (uint32_t& p : logo_.px) p = (p & 0xFF000000u) | tint;
    return true;
}

Image& App::logo(int size) {
    for (auto& entry : logoCache_) {
        if (entry.first == size) return entry.second;
    }
    logoCache_.emplace_back(size, logo_.scaled(size, size));
    return logoCache_.back().second;
}

void App::refreshDevices() {
    // Multicast finds most devices within a second; the subnet scan covers networks that block it.
    core_.refreshDevices(true);
    core_.scanSubnet();
    refreshSpinUntil_ = now_ + 2500;
    toast(tr("Looking for devices..."));
}

bool App::transferActive() const {
    if (installOpen_ && install_.state == nsp::InstallStatus::State::Running) return true;
    return incoming_.state == ls::IncomingState::Pending || incoming_.state == ls::IncomingState::Receiving ||
           outgoing_.state == ls::OutgoingState::Waiting || outgoing_.state == ls::OutgoingState::NeedPin ||
           outgoing_.state == ls::OutgoingState::Sending;
}

void App::refreshSnapshots() {
    devices_ = core_.devices();
    incoming_ = core_.incoming();
    checkReceivedApps();
    ls::OutgoingState previous = outgoing_.state;
    outgoing_ = core_.outgoing();
    // A successful send consumes the selection; failures keep it so the user can retry.
    if (outgoing_.state == ls::OutgoingState::Finished && previous != ls::OutgoingState::Finished && multiTotal_ == 0) {
        selection_.clear();
        editorOpen_ = false;
    }
    settings_ = core_.settings();
    share_ = core_.share();
    network_ = core_.networkStatus();
    self_ = core_.self();
    pollUpdater();
    pollPackageInstall();
    ls::ReceivedMessage m;
    while (core_.popMessage(m)) messages_.push_back(m);
    std::string notice;
    while (core_.popNotice(notice)) toast(notice);
    if (incoming_.state == ls::IncomingState::Pending && incoming_.revision != requestRevision_) {
        requestRevision_ = incoming_.revision;
        requestStage_ = 0;
        requestTrust_ = false;
        requestOnStorage_ = false;
        previews_.clear();
        nsp::Installer* installer = services_.packageInstaller();
        if (installer && requestPackages() > 0) {
            for (const auto& f : incoming_.files) {
                if (previews_.size() >= 8 || !nsp::isPackageName(f.dto.fileName)) continue;
                uint64_t id = 0;
                bool hasVersion = false;
                uint32_t version = 0;
                nsp::parseFileName(f.dto.fileName, id, hasVersion, version);
                // The browser page may have found the title id inside the package, or read its title and icon.
                nsp::PackageInfo sent;
                bool told = core_.packagePeek(incoming_.senderIp, f.dto.fileName, f.dto.size, sent);
                bool sentDetails = told && (!sent.title.empty() || !sent.icon.empty());
                nsp::PackageInfo info;
                if (!id && told && sent.titleId) {
                    id = sent.titleId;
                    info = installer->describe(util::format("[%016llX].nsp", (unsigned long long)id));
                    if (info.installedVersion.empty()) info.title.clear();
                    info.path = f.dto.fileName;
                } else {
                    info = installer->describe(f.dto.fileName);
                }
                // The console only knows titles that are installed, and then tells their installed version.
                bool console = !info.installedVersion.empty();
                updatePreview(info, console ? PackagePreview::Source::Console : PackagePreview::Source::FileName);
                if (sentDetails) {
                    sent.path = f.dto.fileName;
                    if (sent.types.empty() && id) sent.types.push_back(nsp::guessType(id));
                    updatePreview(sent, PackagePreview::Source::Package);
                }
                PackagePreview& p = previews_.back();
                if (id && !console && !sentDetails && settings_.lookupTitles && titles_) {
                    p.applicationId = nsp::applicationId(nsp::guessType(id), id);
                    p.lookingUp = true;
                }
            }
            pollTitleLookups();
            for (int i = 0; i < 2; i++) storageFreeKnown_[i] = installer->freeSpace(nsp::Storage(i), storageFree_[i]);
        }
        requestButton_ = packageRequest() && packageChoiceHasDecline() ? 2 : 1;
    }
}

App::Ctx App::context() const {
    if (!nroOffers_.empty()) return Ctx::UpdatePrompt;
    if (incoming_.state == ls::IncomingState::Receiving && stream_.askDowngrade) return Ctx::DowngradeQuestion;
    // A new transfer request still gets an answer during a long install.
    if (installOpen_ && incoming_.state != ls::IncomingState::Pending) return Ctx::PackageInstall;
    if (!packageOffers_.empty()) return Ctx::PackagePrompt;
    switch (incoming_.state) {
        case ls::IncomingState::Pending: return Ctx::IncomingRequest;
        case ls::IncomingState::Receiving:
        case ls::IncomingState::Finished:
        case ls::IncomingState::Canceled:
        case ls::IncomingState::Failed: return Ctx::ReceiveProgress;
        case ls::IncomingState::Idle: break;
    }
    if (outgoing_.state != ls::OutgoingState::Idle) return Ctx::SendProgress;
    if (whatsNewOpen_) return Ctx::WhatsNew;
    if (!messages_.empty()) return Ctx::Message;
    if (share_.active) return Ctx::Share;
    if (webReceiveOpen_) return Ctx::WebReceive;
    if (browserOpen_) return Ctx::Browser;
    if (albumOpen_) return Ctx::Album;
    if (historyOpen_) return Ctx::History;
    if (logOpen_) return Ctx::Log;
    if (editorOpen_) return Ctx::Editor;
    return Ctx::Tabs;
}

void App::toast(const std::string& text) {
    toast_ = text;
    toastUntil_ = now_ + 2600;
}

void App::switchTab(int delta) {
    int t = (int(tab_) + delta + 3) % 3;
    tab_ = Tab(t);
}

std::string App::trustedBrowsersLabel() const {
    const auto& list = settings_.trustedBrowsers;
    if (list.empty()) return tr("None");
    if (list.size() == 1) return list.front().name;
    return util::format(tr("%zu browsers"), list.size());
}

void App::setQuickSave(ls::QuickSave mode) {
    ls::Settings s = core_.settings();
    if (s.quickSave == mode) return;
    s.quickSave = mode;
    core_.applySettings(s);
    switch (mode) {
        case ls::QuickSave::Off: toast(tr("Quick Save off")); break;
        case ls::QuickSave::Favorites: toast(tr("Quick Save: files from favorite devices are accepted automatically")); break;
        case ls::QuickSave::On: toast(tr("Quick Save on: all incoming files are accepted automatically")); break;
    }
}

std::string App::languageLabel(const std::string& code) {
    std::string name = currentLanguage();
    for (const auto& l : languages()) {
        if (l.code == currentLanguage()) name = l.name;
    }
    return code == "system" ? util::format(tr("System (%s)"), name.c_str()) : name;
}

void App::addDeviceByIp() {
    std::string value;
    if (!services_.editText(tr("IP address of the other device"), "", value, 21, true)) return;
    value = util::trim(value);
    if (value.empty()) return;
    std::string ip = value;
    uint16_t port = ls::kDefaultPort;
    size_t colon = value.find(':');
    if (colon != std::string::npos) {
        ip = value.substr(0, colon);
        int p = atoi(value.c_str() + colon + 1);
        if (p > 0 && p < 65536) port = uint16_t(p);
    }
    uint32_t addr;
    if (!util::parseIpv4(ip, addr)) {
        toast(tr("That is not an IP address, like 192.168.1.20"));
        return;
    }
    core_.addDeviceByAddress(ip, port);
    toast(util::format(tr("Looking for a device at %s..."), ip.c_str()));
}

void App::showTroubleshoot() {
    std::string self = network_.ip.empty() ? tr("not connected") : util::format(tr("%s, port %u"), network_.ip.c_str(), unsigned(settings_.port));
    ls::ReceivedMessage m;
    m.title = tr("Can't find a device?");
    m.text = util::format(tr(
        "\xE2\x80\xA2 Both devices must be on the same Wi-Fi network. Guest networks and routers with \"AP isolation\" "
        "or \"client isolation\" keep devices from seeing each other.\n"
        "\xE2\x80\xA2 Open LocalSend on the other device and keep it on screen while you search.\n"
        "\xE2\x80\xA2 Refresh asks nearby devices to answer and also checks every address on the network, "
        "for networks that block discovery messages (common with phone hotspots).\n"
        "\xE2\x80\xA2 Still nothing? Press \xE2\x88\x92 on the Send tab and type the other device's IP address. "
        "LocalSend shows it on its Receive page or in its settings.\n"
        "\xE2\x80\xA2 On a computer, allow LocalSend through the firewall (TCP and UDP port 53317).\n"
        "\xE2\x80\xA2 Both devices must use the same port. This Switch: %s."), self.c_str());
    messages_.push_back(m);
    messageScroll_ = ListView();
}

void App::enterText() {
    std::string text;
    if (services_.editText(tr("Text to send"), "", text, 2000, false) && !text.empty()) {
        ls::SendItem item;
        item.isText = true;
        item.text = text;
        addSelection(item);
    }
}

void App::addSelection(const ls::SendItem& item) {
    SelectionInfo info;
    info.item = item;
    if (item.isText) {
        std::string firstLine = util::split(item.text, '\n').front();
        info.label = "\xE2\x80\x9C" + util::utf8Truncate(firstLine, 80) + "\xE2\x80\x9D";
        info.size = item.text.size();
    } else {
        struct stat st;
        if (stat(item.path.c_str(), &st) != 0) return;
        info.dir = S_ISDIR(st.st_mode);
        info.size = info.dir ? 0 : uint64_t(st.st_size);
        info.label = util::baseName(item.path);
    }
    selection_.push_back(info);
}

void App::removeSelection(size_t index) {
    if (index < selection_.size()) selection_.erase(selection_.begin() + long(index));
}

bool App::isSelected(const std::string& path) const {
    for (const auto& s : selection_) {
        if (!s.item.isText && s.item.path == path) return true;
    }
    return false;
}

std::string App::deviceKey(const ls::Device& d) {
    return d.info.fingerprint.empty() ? d.ip + ":" + std::to_string(d.info.port) : d.info.fingerprint;
}

bool App::isMarked(const ls::Device& d) const {
    return std::find(marked_.begin(), marked_.end(), deviceKey(d)) != marked_.end();
}

void App::toggleMark(const ls::Device& d) {
    std::string key = deviceKey(d);
    auto it = std::find(marked_.begin(), marked_.end(), key);
    if (it != marked_.end()) marked_.erase(it);
    else marked_.push_back(key);
    if (marked_.size() == 1 && it == marked_.end()) toast(tr("Mark more devices, then press A to send to all of them"));
}

void App::sendToMarked() {
    if (selection_.empty()) {
        toast(tr("Choose files or text to send first"));
        return;
    }
    multiQueue_.clear();
    for (const auto& d : devices_) {
        if (isMarked(d)) multiQueue_.push_back(d);
    }
    marked_.clear();
    if (multiQueue_.empty()) return;
    multiTotal_ = int(multiQueue_.size());
    multiSent_ = 0;
    ls::Device first = multiQueue_.front();
    multiQueue_.erase(multiQueue_.begin());
    sendTo(first);
}

void App::advanceMultiSend() {
    // Moves on to the next marked device a moment after each transfer ends, so its result can be seen.
    if (multiTotal_ == 0) return;
    bool ended = outgoing_.state == ls::OutgoingState::Finished || outgoing_.state == ls::OutgoingState::Declined ||
                 outgoing_.state == ls::OutgoingState::Busy || outgoing_.state == ls::OutgoingState::Failed ||
                 outgoing_.state == ls::OutgoingState::Canceled;
    if (ended && multiRevision_ != outgoing_.revision) {
        multiRevision_ = outgoing_.revision;
        if (outgoing_.state == ls::OutgoingState::Finished) multiSent_++;
        if (outgoing_.state == ls::OutgoingState::Canceled) multiQueue_.clear();
    }
    // Closing the result page early moves on right away.
    bool closed = outgoing_.state == ls::OutgoingState::Idle;
    if (!closed && (!ended || now_ < outgoing_.finishedMs + 1500)) return;
    if (multiQueue_.empty()) {
        if (multiTotal_ > 1) toast(util::format(tr("Sent to %d of %d devices"), multiSent_, multiTotal_));
        if (multiSent_ > 0) {
            selection_.clear();
            editorOpen_ = false;
        }
        multiTotal_ = 0;
        return;
    }
    ls::Device next = multiQueue_.front();
    multiQueue_.erase(multiQueue_.begin());
    core_.closeOutgoing();
    sendTo(next);
    outgoing_ = core_.outgoing();
}

void App::sendTo(const ls::Device& device) {
    if (selection_.empty()) {
        toast(tr("Choose files or text to send first"));
        return;
    }
    std::vector<ls::SendItem> items;
    for (const auto& s : selection_) items.push_back(s.item);
    std::string error;
    if (!core_.startSend(device, items, &error)) {
        toast(error);
        return;
    }
    progressList_ = ListView();
}

void App::activateSendFocus() {
    bool hasSelection = !selection_.empty();
    if (sendRow_ == 0) {
        if (sendCol_ == 0) openBrowser(lastBrowserPath_);
        else if (sendCol_ == 1) openBrowser(lastBrowserPath_, BrowserMode::Folders);
        else if (sendCol_ == 2) enterText();
        else openAlbum();
    } else if (hasSelection && sendRow_ == 1) {
        editorOpen_ = true;
        editorList_ = ListView();
    } else {
        int index = sendRow_ - (hasSelection ? 2 : 1);
        if (index >= 0 && index < int(devices_.size())) sendTo(devices_[size_t(index)]);
    }
}

// Order must match the rows in App::renderSettingsTab.
void App::activateSetting(int row) {
    ls::Settings s = core_.settings();
    std::string value;
    switch (row) {
        case RowAlias:
            if (services_.editText(tr("Device name"), s.alias, value, 32, false)) {
                value = util::trim(value);
                if (!value.empty()) {
                    s.alias = value;
                    core_.applySettings(s);
                }
            }
            break;
        case RowLanguage: {
            // Cycles through the console language, then each available language.
            const auto& langs = languages();
            size_t i = 0;
            while (i < langs.size() && langs[i].code != s.language) i++;
            s.language = s.language == "system" ? langs.front().code : i + 1 < langs.size() ? langs[i + 1].code : "system";
            core_.applySettings(s);
            setLanguage(s.language);
            break;
        }
        case RowQuickSave: setQuickSave(s.quickSave == ls::QuickSave::On ? ls::QuickSave::Off : ls::QuickSave::On); break;
        case RowQuickSaveFavorites:
            setQuickSave(s.quickSave == ls::QuickSave::Favorites ? ls::QuickSave::Off : ls::QuickSave::Favorites);
            break;
        case RowRequirePin:
            if (!s.requirePin && s.pin.empty()) {
                if (!services_.editText(tr("PIN for incoming transfers"), "", value, 16, false) || util::trim(value).empty()) break;
                s.pin = util::trim(value);
            }
            s.requirePin = !s.requirePin;
            core_.applySettings(s);
            break;
        case RowPin:
            if (services_.editText(tr("PIN for incoming transfers"), s.pin, value, 16, false)) {
                s.pin = util::trim(value);
                if (s.pin.empty()) s.requirePin = false;
                core_.applySettings(s);
            }
            break;
        case RowSaveDir: openBrowser(s.saveDir, BrowserMode::SaveFolder); break;
        case RowSaveSubfolder:
            s.saveSubfolder = s.saveSubfolder == "none" ? "sender" : s.saveSubfolder == "sender" ? "date" : "none";
            core_.applySettings(s);
            break;
        case RowTrustedBrowsers:
            if (s.trustedBrowsers.empty()) {
                toast(tr("Browsers that scan the code in \"Receive from a browser\" are trusted"));
            } else {
                size_t n = s.trustedBrowsers.size();
                s.trustedBrowsers.clear();
                core_.applySettings(s);
                toast(util::format(n == 1 ? tr("Forgot %zu browser. It will be asked about again.") : tr("Forgot %zu browsers. They will be asked about again."), n));
            }
            break;
        case RowPort:
            if (services_.editText(tr("Port"), std::to_string(s.port), value, 5, true)) {
                int port = atoi(value.c_str());
                if (port < 1024 || port > 65535) {
                    toast(tr("Choose a port between 1024 and 65535"));
                } else if (port != s.port) {
                    s.port = uint16_t(port);
                    core_.applySettings(s);
                    toast(tr("Port changed. Other devices must use the same port."));
                }
            }
            break;
        case RowDebugLog:
            s.debugLog = !s.debugLog;
            core_.applySettings(s);
            toast(s.debugLog ? util::format(tr("Writing a log to %s"), util::joinPath(plat::dataDir(), "log.txt").c_str()) : tr("Debug log off"));
            break;
        case RowTroubleshoot: showTroubleshoot(); break;
        case RowViewLog: openLog(); break;
        case RowDiscoverable:
            s.discoverable = !s.discoverable;
            core_.applySettings(s);
            toast(s.discoverable ? tr("Other devices can find this Switch") : tr("Hidden: this Switch can still send and receive by IP"));
            break;
        case RowEncryption:
            s.encryption = !s.encryption;
            core_.applySettings(s);
            toast(s.encryption ? tr("Receiving over HTTPS") : tr("Receiving over plain HTTP"));
            break;
        case RowMulticast:
            if (services_.editText(tr("Multicast address (default 224.0.0.167)"), s.multicastGroup, value, 15, true)) {
                value = util::trim(value);
                if (value.empty()) value = ls::kMulticastGroup;
                uint32_t addr;
                uint32_t first = util::parseIpv4(value, addr) ? (ntohl(addr) >> 24) : 0;
                if (first < 224 || first > 239) {
                    toast(tr("Use a multicast address from 224.0.0.0 to 239.255.255.255"));
                } else if (value != s.multicastGroup) {
                    s.multicastGroup = value;
                    core_.applySettings(s);
                    toast(tr("Other devices must use the same multicast address"));
                }
            }
            break;
        case RowUpdate: activateUpdate(); break;
        case RowWhatsNew: openWhatsNew(""); break;
        case RowCheckUpdates:
            s.checkUpdates = !s.checkUpdates;
            core_.applySettings(s);
            break;
        case RowLookupTitles:
            s.lookupTitles = !s.lookupTitles;
            core_.applySettings(s);
            break;
        case RowFingerprint: toast(tr("Fingerprint identifies this device to others")); break;
        default: break;
    }
}

void App::openBrowser(const std::string& path, BrowserMode mode) {
    browserOpen_ = true;
    browserMode_ = mode;
    loadDirectory(util::isDirectory(path) ? path : std::string(kBrowseRoot));
}

void App::chooseSaveFolder() {
    ls::Settings s = core_.settings();
    s.saveDir = browserPath_;
    core_.applySettings(s);
    browserOpen_ = false;
    toast(util::format(tr("Received files will be saved to %s"), browserPath_.c_str()));
}

void App::createFolder() {
    std::string name;
    if (!services_.editText(tr("New folder name"), "", name, 64, false)) return;
    name = util::trim(name);
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:*?\"<>|") != std::string::npos) {
        toast(tr("That folder name is not allowed"));
        return;
    }
    std::string path = util::joinPath(browserPath_, name);
    if (!util::makeDirs(path)) {
        toast(tr("Could not create that folder"));
        return;
    }
    loadDirectory(path);
}

void App::selectCurrentFolder() {
    if (browserPath_ == kBrowseRoot) {
        toast(tr("Open a folder first, or pick one from the list"));
        return;
    }
    BrowserEntry e;
    e.name = util::baseName(browserPath_);
    e.path = browserPath_;
    e.dir = true;
    browserToggle(e);
}

void App::loadDirectory(const std::string& path) {
    entries_.clear();
    browserError_.clear();
    browserPath_ = path;
    if (browserMode_ != BrowserMode::SaveFolder) lastBrowserPath_ = path;
    browserList_ = ListView();
    DIR* dir = opendir(path.c_str());
    if (!dir) {
        browserError_ = tr("Could not open this folder");
        return;
    }
    while (dirent* e = readdir(dir)) {
        std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        BrowserEntry entry;
        entry.name = name;
        entry.path = util::joinPath(path, name);
        struct stat st;
        if (stat(entry.path.c_str(), &st) != 0) continue;
        entry.dir = S_ISDIR(st.st_mode);
        entry.size = entry.dir ? 0 : uint64_t(st.st_size);
        entries_.push_back(entry);
    }
    closedir(dir);
    // Album folders are named by date, newest is most useful first.
    bool newestFirst = util::startsWith(path, kAlbumPath) && std::string(kAlbumPath) != kBrowseRoot;
    std::sort(entries_.begin(), entries_.end(), [newestFirst](const BrowserEntry& a, const BrowserEntry& b) {
        if (a.dir != b.dir) return a.dir;
        std::string la = util::toLower(a.name), lb = util::toLower(b.name);
        return newestFirst ? la > lb : la < lb;
    });
}

void App::browserToggle(const BrowserEntry& e) {
    for (size_t i = 0; i < selection_.size(); i++) {
        if (!selection_[i].item.isText && selection_[i].item.path == e.path) {
            removeSelection(i);
            return;
        }
    }
    ls::SendItem item;
    item.path = e.path;
    addSelection(item);
}

void App::browserActivate() {
    if (browserList_.focus < 0 || browserList_.focus >= int(entries_.size())) return;
    BrowserEntry e = entries_[size_t(browserList_.focus)];
    if (e.dir) loadDirectory(e.path);
    else if (browserMode_ == BrowserMode::Files) browserToggle(e);
}

void App::browserBack() {
    std::string root = kBrowseRoot;
    if (browserPath_ == root || util::parentPath(browserPath_).empty() || browserPath_ == "/") {
        browserOpen_ = false;
        return;
    }
    std::string from = browserPath_;
    loadDirectory(util::parentPath(browserPath_));
    for (size_t i = 0; i < entries_.size(); i++) {
        if (entries_[i].path == from || util::joinPath(browserPath_, entries_[i].name) == from) {
            browserList_.focus = int(i);
            browserList_.layout(int(entries_.size()), browserList_.rowH, browserList_.viewH);
            browserList_.reveal();
        }
    }
}

void App::checkReceivedApps() {
    if (incoming_.state != ls::IncomingState::Finished || incoming_.revision == updateCheckedRevision_) return;
    updateCheckedRevision_ = incoming_.revision;
    std::vector<nro::Installed> installed;
    bool scanned = false;
    std::string appsDir = plat::homebrewDir();
    for (const auto& f : incoming_.files) {
        if (f.state != ls::FileState::Done) continue;
        std::string ext = util::toLower(util::extension(f.path));
        if (ext != "nro") continue;
        NroOffer offer;
        if (!nro::readInfo(f.path, offer.info, true)) continue;
        offer.path = f.path;
        offer.sender = incoming_.sender.alias;
        if (offer.info.title == kAppTitle) {
            offer.kind = NroOffer::Kind::Self;
        } else {
            if (!scanned) installed = nro::findInstalled(appsDir, plat::homebrewMenuPath()), scanned = true;
            for (const auto& app : installed) {
                if (app.path == f.path || !nro::sameApp(app.info, offer.info)) continue;
                offer.kind = NroOffer::Kind::Update;
                offer.target = app.path;
                offer.installedVersion = app.info.version;
                break;
            }
            if (offer.target.empty()) {
                // Already saved where the Homebrew Menu finds it.
                std::string dir = util::parentPath(f.path);
                if (dir == appsDir || util::parentPath(dir) == appsDir) continue;
                offer.target = nro::installPath(appsDir, offer.info);
            }
            if (!offer.info.icon.empty()) offer.icon.loadJpegMemory(offer.info.icon, 96, 96);
        }
        offer.info.icon.clear();
        nroOffers_.push_back(std::move(offer));
    }
    updateButton_ = 1;
}

void App::pollUpdater() {
    if (!updater_) return;
    using State = ls::Updater::State;
    if (!autoChecked_ && settings_.checkUpdates && !network_.ip.empty()) {
        autoChecked_ = true;
        updater_->check();
    }
    State previous = update_.state;
    update_ = updater_->status();
    if (update_.state == previous) return;
    switch (update_.state) {
        case State::Available:
            if (updateManual_) toast(util::format(tr("Version %s is available. Press A to download it."), update_.latest.c_str()));
            else noticeUntil_ = now_ + 9000;
            break;
        case State::UpToDate:
            if (updateManual_) toast(tr("LocalSend NX is up to date"));
            break;
        case State::Downloaded: offerDownloadedUpdate(); break;
        case State::Failed:
            core_.log("Update check failed: %s", update_.error.c_str());
            if (updateManual_) toast((previous == State::Downloading ? tr("Update failed: ") : tr("Couldn't check for updates: ")) + update_.error);
            break;
        default: break;
    }
    if (update_.state != State::Checking && update_.state != State::Downloading) updateManual_ = false;
}

void App::activateUpdate() {
    if (!updater_) return;
    using State = ls::Updater::State;
    noticeUntil_ = 0;
    switch (update_.state) {
        case State::Checking:
        case State::Downloading: break;
        case State::Available:
            updateManual_ = true;
            updater_->download();
            break;
        case State::Downloaded: offerDownloadedUpdate(); break;
        default:
            updateManual_ = true;
            updater_->check();
            break;
    }
}

void App::offerDownloadedUpdate() {
    NroOffer offer;
    if (!nro::readInfo(update_.path, offer.info)) return;
    offer.kind = NroOffer::Kind::Self;
    offer.path = update_.path;
    nroOffers_.push_back(std::move(offer));
    updateButton_ = 1;
}

void App::openUpdateSetting() {
    noticeUntil_ = 0;
    tab_ = Tab::Settings;
    railFocus_ = false;
    for (int i = 0; i < int(settingsRows_.size()); i++) {
        if (settingsRows_[size_t(i)] == RowUpdate) settingsList_.focus = i;
    }
    settingsList_.reveal();
}

bool App::updateWaiting() const {
    return update_.state == ls::Updater::State::Available || update_.state == ls::Updater::State::Downloaded;
}

std::string App::updateStatusLabel() const {
    using State = ls::Updater::State;
    switch (update_.state) {
        case State::Checking: return tr("Checking...");
        case State::UpToDate: return tr("Up to date");
        case State::Available: return util::format(tr("Version %s available"), update_.latest.c_str());
        case State::Downloading:
            if (update_.total == 0) return tr("Downloading...");
            return util::format(tr("Downloading %d%%"), int(update_.done * 100 / update_.total));
        case State::Downloaded: return tr("Ready to install");
        case State::Failed: return tr("Couldn't check");
        default: return tr("Check now");
    }
}

void App::skipNroOffer() {
    if (!nroOffers_.empty()) nroOffers_.pop_front();
    updateButton_ = 1;
}

void App::acceptNroOffer() {
    if (nroOffers_.empty()) return;
    NroOffer offer = std::move(nroOffers_.front());
    skipNroOffer();
    std::string error;
    const char* title = offer.info.title.c_str();
    const char* version = offer.info.version.c_str();
    if (offer.kind == NroOffer::Kind::Self) {
        if (!services_.installUpdate(offer.path, error)) {
            core_.log("Update failed: %s", error.c_str());
            toast(tr("Update failed: ") + error);
            return;
        }
        core_.log("Installed LocalSend NX %s", version);
        nroOffers_.clear();
        core_.closeIncoming();
        if (services_.relaunch()) {
            exit_ = true;
        } else {
            toast(util::format(tr("Updated to %s. Restart LocalSend NX to use it."), version));
        }
        return;
    }
    bool install = offer.kind == NroOffer::Kind::Install;
    if (!nro::moveInto(offer.path, offer.target, error)) {
        core_.log("%s %s failed: %s", install ? "Installing" : "Updating", title, error.c_str());
        toast((install ? tr("Install failed: ") : tr("Update failed: ")) + error);
        return;
    }
    core_.log("%s %s %s at %s", install ? "Installed" : "Updated", title, version, offer.target.c_str());
    core_.moveHistoryPath(offer.path, offer.target);
    if (install) toast(util::format(tr("Installed %s. Open it from the Homebrew Menu."), title));
    else toast(util::format(tr("Updated %s."), title));
}

void App::offerPackage(const std::string& path, const std::string& sender) {
    if (!services_.packageInstaller()) return;
    PackageOffer offer;
    offer.path = path;
    offer.sender = sender;
    FILE* f = fopen(path.c_str(), "rb");
    if (f) {
        fseeko(f, 0, SEEK_END);
        offer.size = uint64_t(ftello(f));
        fclose(f);
    }
    packageOffers_.push_back(offer);
    packageButton_ = 2;
}

void App::acceptPackageOffer() {
    if (packageOffers_.empty()) return;
    if (packageButton_ == 0) {
        packageOffers_.pop_front();
        packageButton_ = 2;
        return;
    }
    installing_ = packageOffers_.front();
    packageOffers_.pop_front();
    installStorage_ = packageButton_ == 1 ? nsp::Storage::System : nsp::Storage::SdCard;
    packageButton_ = 2;
    startPackageInstall(false);
}

void App::startPackageInstall(bool allowDowngrade) {
    nsp::Installer* installer = services_.packageInstaller();
    if (!installer) return;
    if (!installer->start(installing_.path, installStorage_, allowDowngrade)) {
        toast(tr("Another package is still installing"));
        return;
    }
    core_.log("Installing %s to %s", installing_.path.c_str(), installStorage_ == nsp::Storage::SdCard ? "the SD card" : "system memory");
    install_ = nsp::InstallStatus();
    install_.state = nsp::InstallStatus::State::Running;
    installOpen_ = true;
    installButton_ = 0;
    installStartedMs_ = now_;
}

std::string App::packageTitle(const PackageOffer& offer) const {
    return offer.info.title.empty() ? util::baseName(offer.path) : offer.info.title;
}

std::string App::packageKind(const PackageOffer& offer) const {
    return packageKind(offer.info);
}

std::string App::packageKind(const nsp::PackageInfo& info) const {
    std::string out;
    for (uint8_t type : info.types) {
        const char* kind = type == nsp::MetaApplication ? tr("Game")
                           : type == nsp::MetaPatch     ? tr("Update")
                           : type == nsp::MetaAddOnContent ? tr("DLC")
                                                        : tr("Other content");
        if (out.find(kind) != std::string::npos) continue;
        if (!out.empty()) out += " + ";
        out += kind;
    }
    if (out.empty()) return info.displayVersion;
    if (!info.displayVersion.empty()) return out + "  \xC2\xB7  " + info.displayVersion;
    if (info.version == 0) return out;
    return out + util::format("  \xC2\xB7  v%u", info.version);
}

size_t App::requestPackages() const {
    if (!services_.packageInstaller()) return 0;
    return size_t(std::count_if(incoming_.files.begin(), incoming_.files.end(),
                                [](const ls::TransferFile& f) { return nsp::isPackageName(f.dto.fileName); }));
}

bool App::packageChoiceHasDecline() const {
    size_t packages = requestPackages();
    return packages > 0 && packages == incoming_.files.size() && !incoming_.autoAccepted;
}

// Quick save accepts the request itself, so only the package question is left.
bool App::packageRequest() const {
    if (incoming_.packageChoice != ls::PackageChoice::Ask) return false;
    return requestPackages() > 0 && (packageChoiceHasDecline() || requestStage_ == 1 || incoming_.autoAccepted);
}

void App::decidePackages(bool install) {
    core_.log("%s the packages%s", install ? "Installing" : "Saving",
              install ? (installStorage_ == nsp::Storage::SdCard ? " to the SD card" : " to system memory") : "");
    core_.decideIncoming(true, install, installStorage_, requestTrust_);
}

void App::requestActivate() {
    if (packageRequest()) {
        bool decline = packageChoiceHasDecline();
        if (decline && requestButton_ == 0) core_.decideIncoming(false);
        else decidePackages(requestButton_ == (decline ? 2 : 1));
        return;
    }
    if (requestButton_ == 0) {
        core_.decideIncoming(false);
        return;
    }
    requestTrust_ = requestButton_ == 2 && incoming_.canTrust;
    if (requestPackages() > 0 && incoming_.packageChoice == ls::PackageChoice::Ask) {
        requestStage_ = 1;
        requestButton_ = 1;
        requestOnStorage_ = false;
    } else {
        core_.decideIncoming(true, false, installStorage_, requestTrust_);
    }
}

const App::PackagePreview* App::preview(const std::string& fileName) const {
    for (const auto& p : previews_) {
        if (p.name == fileName) return &p;
    }
    return nullptr;
}

void App::pollTitleLookups() {
    if (!titles_) return;
    for (auto& p : previews_) {
        if (!p.lookingUp) continue;
        ls::TitleLookup::Title t = titles_->get(p.applicationId);
        if (t.state == ls::TitleLookup::Title::State::Pending) continue;
        p.lookingUp = false;
        if (t.state != ls::TitleLookup::Title::State::Found || p.source != PackagePreview::Source::FileName) continue;
        p.info.title = t.name;
        p.source = PackagePreview::Source::Online;
        if (!t.icon.empty() && p.icon.empty()) {
            p.icon.loadJpegMemory(t.icon, 72, 72);
            p.smallIcon.loadJpegMemory(t.icon, 44, 44);
        }
    }
}

void App::updatePreview(nsp::PackageInfo info, PackagePreview::Source source) {
    PackagePreview* p = nullptr;
    for (auto& existing : previews_) {
        if (existing.name == info.path) p = &existing;
    }
    if (!p) {
        previews_.push_back(PackagePreview());
        p = &previews_.back();
        p->name = info.path;
    }
    if (source < p->source && !info.title.empty()) info.title = p->info.title;
    if (source >= p->source) p->source = source;
    if (source >= PackagePreview::Source::Console) p->lookingUp = false;
    // Details read from the content replace the guesses from the name, but don't erase what only the guess knew.
    if (info.title.empty()) info.title = p->info.title;
    if (info.installedVersion.empty()) info.installedVersion = p->info.installedVersion;
    if (info.types.empty()) {
        info.types = p->info.types;
        info.version = p->info.version;
    }
    if (!info.icon.empty()) {
        p->icon.loadJpegMemory(info.icon, 72, 72);
        p->smallIcon.loadJpegMemory(info.icon, 44, 44);
    }
    info.icon.clear();
    p->info = std::move(info);
}

void App::pollPackageInstall() {
    nsp::Installer* installer = services_.packageInstaller();
    if (!installer) return;
    pollTitleLookups();
    bool streaming = incoming_.state == ls::IncomingState::Receiving &&
                     std::any_of(incoming_.files.begin(), incoming_.files.end(), [](const ls::TransferFile& f) { return f.install; });
    if (streaming) {
        nsp::InstallStatus previous = stream_;
        stream_ = installer->status();
        if (!stream_.streaming) {
            stream_ = nsp::InstallStatus();
        } else {
            if (stream_.infoRevision != previous.infoRevision || stream_.streamName != previous.streamName) {
                updatePreview(installer->inspection(), PackagePreview::Source::Console);
            }
            if (stream_.askDowngrade && !previous.askDowngrade) installButton_ = 0;
        }
    } else {
        stream_ = nsp::InstallStatus();
    }
    if (!packageOffers_.empty() && !installOpen_) {
        PackageOffer& offer = packageOffers_.front();
        if (!offer.inspecting) {
            offer.inspecting = true;
            installer->inspect(offer.path);
        } else if (!offer.inspected) {
            nsp::PackageInfo info = installer->inspection();
            if (info.done && info.path == offer.path) {
                offer.inspected = true;
                if (!info.icon.empty()) offer.icon.loadJpegMemory(info.icon, 96, 96);
                info.icon.clear();
                offer.info = std::move(info);
            }
        }
    }
    if (!installOpen_ || install_.state != nsp::InstallStatus::State::Running) return;
    install_ = installer->status();
    std::string name = !install_.title.empty() ? install_.title : packageTitle(installing_);
    if (install_.state == nsp::InstallStatus::State::Done) {
        installOpen_ = false;
        core_.log("Install finished: %d installed, %d already there", install_.installed, install_.skipped);
        if (install_.installed == 0) toast(util::format(tr("%s is already installed."), name.c_str()));
        else toast(util::format(tr("Installed %s. Find it on the HOME menu."), name.c_str()));
    } else if (install_.state == nsp::InstallStatus::State::Failed) {
        core_.log("Install failed: %s", install_.error.c_str());
        if (install_.canceled) {
            installOpen_ = false;
            toast(tr("Install canceled"));
        }
    }
}

void App::packageInstallHints(std::vector<Hint>& h) {
    using State = nsp::InstallStatus::State;
    if (install_.state == State::Running) {
        h.push_back({'B', tr("Cancel"), [this] {
                         if (nsp::Installer* installer = services_.packageInstaller()) installer->cancel();
                     }});
    } else if (install_.newerInstalled) {
        h.push_back({'A', installButton_ == 1 ? tr("Install anyway") : tr("Cancel"), [this] {
                         if (installButton_ == 1) startPackageInstall(true);
                         else installOpen_ = false;
                     }});
        h.push_back({'B', tr("Cancel"), [this] { installOpen_ = false; }});
    } else {
        h.push_back({'A', tr("OK"), [this] { installOpen_ = false; }});
    }
}

void App::dismissTransfer() {
    Ctx ctx = context();
    if (ctx == Ctx::ReceiveProgress) {
        if (incoming_.state == ls::IncomingState::Receiving) core_.cancelIncoming();
        else core_.closeIncoming();
    } else if (ctx == Ctx::SendProgress) {
        if (transferActive()) core_.cancelSend();
        else core_.closeOutgoing();
    }
}

std::vector<App::Hint> App::hints() {
    std::vector<Hint> h;
    switch (context()) {
        case Ctx::UpdatePrompt:
            h.push_back({'A', updateButton_ == 0 ? tr("Not now") : nroOffers_.front().kind == NroOffer::Kind::Install ? tr("Install") : tr("Update"),
                         [this] {
                             if (updateButton_ == 1) acceptNroOffer();
                             else skipNroOffer();
                         }});
            h.push_back({'B', tr("Not now"), [this] { skipNroOffer(); }});
            break;
        case Ctx::PackagePrompt:
            h.push_back({'A', packageButton_ == 0 ? tr("Not now") : tr("Install"), [this] { acceptPackageOffer(); }});
            h.push_back({'B', tr("Not now"), [this] {
                             packageButton_ = 0;
                             acceptPackageOffer();
                         }});
            break;
        case Ctx::PackageInstall: packageInstallHints(h); break;
        case Ctx::IncomingRequest:
            if (packageRequest()) {
                bool decline = packageChoiceHasDecline();
                int saveButton = decline ? 1 : 0;
                if (requestOnStorage_) {
                    h.push_back({'A', tr("Change"), [this] {
                                     installStorage_ = installStorage_ == nsp::Storage::SdCard ? nsp::Storage::System : nsp::Storage::SdCard;
                                 }});
                } else {
                    const char* label = requestButton_ == saveButton ? tr("Save file") : requestButton_ > saveButton ? tr("Install") : tr("Decline");
                    h.push_back({'A', label, [this] { requestActivate(); }});
                }
                if (decline) {
                    h.push_back({'B', tr("Decline"), [this] { core_.decideIncoming(false); }});
                } else if (incoming_.autoAccepted) {
                    h.push_back({'B', tr("Save file"), [this] { decidePackages(false); }});
                } else {
                    h.push_back({'B', tr("Back"), [this] {
                                     requestStage_ = 0;
                                     requestButton_ = 1;
                                 }});
                }
                break;
            }
            h.push_back({'A', requestButton_ == 2 ? tr("Always accept") : requestButton_ == 1 ? tr("Accept") : tr("Decline"),
                         [this] { requestActivate(); }});
            h.push_back({'B', tr("Decline"), [this] { core_.decideIncoming(false); }});
            break;
        case Ctx::DowngradeQuestion:
            h.push_back({'A', installButton_ == 1 ? tr("Install anyway") : tr("Cancel"), [this] {
                             if (nsp::Installer* installer = services_.packageInstaller()) installer->answer(installButton_ == 1);
                         }});
            h.push_back({'B', tr("Cancel"), [this] {
                             if (nsp::Installer* installer = services_.packageInstaller()) installer->answer(false);
                         }});
            break;
        case Ctx::ReceiveProgress:
            if (incoming_.state == ls::IncomingState::Receiving) {
                h.push_back({'B', tr("Cancel"), [this] { core_.cancelIncoming(); }});
            } else {
                h.push_back({'A', tr("Done"), [this] { core_.closeIncoming(); }});
            }
            break;
        case Ctx::SendProgress:
            if (outgoing_.state == ls::OutgoingState::NeedPin) {
                h.push_back({'A', tr("Enter PIN"), [this] { pinPrompted_ = false; }});
            }
            if (transferActive()) {
                h.push_back({'B', tr("Cancel"), [this] { core_.cancelSend(); }});
            } else {
                if (outgoing_.state == ls::OutgoingState::Failed || outgoing_.state == ls::OutgoingState::Busy ||
                    outgoing_.state == ls::OutgoingState::Declined) {
                    h.push_back({'Y', tr("Retry"), [this] {
                                     ls::Device target = outgoing_.target;
                                     core_.closeOutgoing();
                                     sendTo(target);
                                 }});
                }
                h.push_back({'A', tr("Done"), [this] { core_.closeOutgoing(); }});
            }
            break;
        case Ctx::WhatsNew:
            h.push_back({'A', tr("Got it"), [this] { closeWhatsNew(); }});
            h.push_back({'B', tr("Close"), [this] { closeWhatsNew(); }});
            break;
        case Ctx::Message:
            h.push_back({'A', tr("Close"), [this] {
                             if (!messages_.empty()) messages_.pop_front();
                             messageScroll_ = ListView();
                         }});
            break;
        case Ctx::Browser: {
            bool onDir = browserList_.focus < int(entries_.size()) && entries_[size_t(browserList_.focus)].dir;
            if (browserMode_ == BrowserMode::SaveFolder) {
                if (onDir) h.push_back({'A', tr("Open"), [this] { browserActivate(); }});
                h.push_back({'X', tr("Save here"), [this] { chooseSaveFolder(); }});
                h.push_back({'Y', tr("New folder"), [this] { createFolder(); }});
                h.push_back({'B', tr("Back"), [this] { browserBack(); }});
                h.push_back({'+', tr("Cancel"), [this] { browserOpen_ = false; }});
                break;
            }
            if (browserMode_ == BrowserMode::Folders) {
                if (onDir) {
                    h.push_back({'A', tr("Open"), [this] { browserActivate(); }});
                    h.push_back({'Y', tr("Select folder"), [this] {
                                     if (browserList_.focus < int(entries_.size())) browserToggle(entries_[size_t(browserList_.focus)]);
                                 }});
                }
                if (browserPath_ != kBrowseRoot) {
                    h.push_back({'X', isSelected(browserPath_) ? tr("Unselect this folder") : tr("Select this folder"),
                                 [this] { selectCurrentFolder(); }});
                }
            } else if (!entries_.empty()) {
                h.push_back({'A', onDir ? tr("Open") : tr("Select"), [this] { browserActivate(); }});
                if (onDir) {
                    h.push_back({'Y', tr("Select folder"), [this] {
                                     if (browserList_.focus < int(entries_.size())) browserToggle(entries_[size_t(browserList_.focus)]);
                                 }});
                }
                h.push_back({'X', tr("Select all"), [this] {
                                 bool all = true;
                                 for (const auto& e : entries_) {
                                     if (!e.dir && !isSelected(e.path)) all = false;
                                 }
                                 for (const auto& e : entries_) {
                                     if (!e.dir && isSelected(e.path) == all) browserToggle(e);
                                 }
                             }});
            }
            h.push_back({'B', tr("Back"), [this] { browserBack(); }});
            h.push_back({'+', tr("Done"), [this] { browserOpen_ = false; }});
            break;
        }
        case Ctx::Album: albumHints(h); break;
        case Ctx::History: historyHints(h); break;
        case Ctx::Share: shareHints(h); break;
        case Ctx::WebReceive: h.push_back({'B', tr("Back"), [this] { webReceiveOpen_ = false; }}); break;
        case Ctx::Log:
            h.push_back({'Y', tr("Reload"), [this] { openLog(); }});
            h.push_back({'B', tr("Back"), [this] { logOpen_ = false; }});
            break;
        case Ctx::Editor:
            if (!selection_.empty()) {
                h.push_back({'A', tr("Remove"), [this] { removeSelection(size_t(editorList_.focus)); }});
                h.push_back({'X', tr("Clear all"), [this] {
                                 selection_.clear();
                                 editorOpen_ = false;
                             }});
            }
            h.push_back({'B', tr("Close"), [this] { editorOpen_ = false; }});
            break;
        case Ctx::Tabs:
            // Buttons drawn on screen show their controller button, so only the rest are listed here.
            if (railFocus_) {
                h.push_back({'A', tr("Open"), [this] { railFocus_ = false; }});
            } else if (tab_ == Tab::Send) {
                int deviceIndex = sendRow_ - (selection_.empty() ? 1 : 2);
                bool onDevice = deviceIndex >= 0 && deviceIndex < int(devices_.size());
                if (onDevice && !marked_.empty()) {
                    h.push_back({'A', util::format(tr("Send to %zu"), marked_.size()), [this] { sendToMarked(); }});
                } else if (sendRow_ == 1 && !selection_.empty()) {
                    h.push_back({'A', "", [this] { activateSendFocus(); }});
                } else {
                    h.push_back({'A', onDevice ? tr("Send") : tr("Select"), [this] { activateSendFocus(); }});
                }
                if (onDevice) {
                    ls::Device dev = devices_[size_t(deviceIndex)];
                    h.push_back({'Y', isMarked(dev) ? tr("Unmark") : tr("Mark"), [this, dev] { toggleMark(dev); }});
                    h.push_back({'X', dev.favorite ? tr("Unfavorite") : tr("Favorite"), [this, dev] {
                                     core_.setFavorite(dev, !dev.favorite);
                                     toast(dev.favorite ? util::format(tr("%s removed from favorites"), dev.info.alias.c_str())
                                                        : util::format(tr("%s added to favorites"), dev.info.alias.c_str()));
                                 }});
                } else if (sendRow_ == 1 && !selection_.empty()) {
                    h.push_back({'X', "", [this] { shareSelection(); }});
                } else if (!selection_.empty()) {
                    h.push_back({'X', tr("Edit selection"), [this] {
                                     editorOpen_ = true;
                                     editorList_ = ListView();
                                 }});
                } else if (devices_.empty()) {
                    h.push_back({'X', tr("Help"), [this] { showTroubleshoot(); }});
                }
                h.push_back({'-', "", [this] { addDeviceByIp(); }});
            } else if (tab_ == Tab::Receive) {
                h.push_back({'A', tr("Open"), [this] {
                                 if (receiveFocus_ == 1) openHistory();
                                 else webReceiveOpen_ = true;
                             }});
            } else {
                int row = settingsRowAt(settingsList_.focus);
                const char* label = tr("Change");
                if (row == RowUpdate) {
                    label = update_.state == ls::Updater::State::Available    ? tr("Download")
                            : update_.state == ls::Updater::State::Downloaded ? tr("Install")
                                                                               : tr("Check");
                }
                h.push_back({'A', label, [this, row] { activateSetting(row); }});
            }
            // Shortcuts for the Receive tab's buttons, which can also be reached with the D-pad.
            if (tab_ == Tab::Receive) {
                h.push_back({'X', "", [this] { openHistory(); }});
                h.push_back({'-', "", [this] { webReceiveOpen_ = true; }});
            }
            if (tab_ == Tab::Send) {
                int deviceIndex = sendRow_ - (selection_.empty() ? 1 : 2);
                bool onDevice = !railFocus_ && deviceIndex >= 0 && deviceIndex < int(devices_.size());
                if (!onDevice) h.push_back({'Y', tr("Refresh"), [this] { refreshDevices(); }});
            }
            if (!railFocus_) h.push_back({'B', tr("Back"), [this] { railFocus_ = true; }});
            h.push_back({'+', tr("Exit"), [this] { exit_ = true; }});
            break;
    }
    return h;
}

void App::navigate(const Input& in) {
    int dy = (in.repeat & BtnDown ? 1 : 0) - (in.repeat & BtnUp ? 1 : 0);
    int dx = (in.repeat & BtnRight ? 1 : 0) - (in.repeat & BtnLeft ? 1 : 0);
    switch (context()) {
        case Ctx::UpdatePrompt:
            if (dx < 0) updateButton_ = 0;
            if (dx > 0) updateButton_ = 1;
            break;
        case Ctx::PackagePrompt:
            packageButton_ = std::clamp(packageButton_ + dx, 0, 2);
            break;
        case Ctx::PackageInstall:
            if (dx < 0) installButton_ = 0;
            if (dx > 0) installButton_ = 1;
            break;
        case Ctx::IncomingRequest:
            if (packageRequest()) {
                if (dy < 0) requestOnStorage_ = true;
                if (dy > 0) requestOnStorage_ = false;
                if (requestOnStorage_ && dx) {
                    installStorage_ = dx < 0 ? nsp::Storage::SdCard : nsp::Storage::System;
                } else if (dx) {
                    requestButton_ = std::clamp(requestButton_ + dx, 0, packageChoiceHasDecline() ? 2 : 1);
                }
                break;
            }
            if (dx) requestButton_ = std::clamp(requestButton_ + dx, 0, incoming_.canTrust ? 2 : 1);
            break;
        case Ctx::DowngradeQuestion:
            if (dx < 0) installButton_ = 0;
            if (dx > 0) installButton_ = 1;
            break;
        case Ctx::ReceiveProgress:
        case Ctx::SendProgress:
            if (dy) progressList_.move(dy);
            break;
        case Ctx::Message:
            messageScroll_.scroll += dy * 40 + int(in.scroll * 14);
            break;
        case Ctx::WhatsNew:
            whatsNewScroll_.scroll += dy * 40 + int(in.scroll * 14);
            break;
        case Ctx::Browser:
            if (dy) browserList_.move(dy);
            if (in.down & (BtnL | BtnZL)) browserList_.move(-8);
            if (in.down & (BtnR | BtnZR)) browserList_.move(8);
            if (in.down & BtnLeft) browserBack();
            if (in.scroll != 0) browserList_.scroll = std::max(0, std::min(browserList_.maxScroll(), browserList_.scroll + int(in.scroll * 16)));
            break;
        case Ctx::Album:
            if (dx || dy) albumMove(dx, dy);
            if (in.down & (BtnL | BtnZL)) albumMove(0, -3);
            if (in.down & (BtnR | BtnZR)) albumMove(0, 3);
            if (in.scroll != 0) albumScroll_.scroll = std::max(0, std::min(albumScroll_.maxScroll(), albumScroll_.scroll + int(in.scroll * 16)));
            break;
        case Ctx::Share:
            if (dx < 0) visitorButton_ = 0;
            if (dx > 0) visitorButton_ = 1;
            break;
        case Ctx::WebReceive: break;
        case Ctx::Log:
            logScroll_.scroll = std::max(0, std::min(logScroll_.maxScroll(), logScroll_.scroll + dy * logScroll_.rowH * 2 + int(in.scroll * 14)));
            if (in.down & (BtnL | BtnZL)) logScroll_.scroll = std::max(0, logScroll_.scroll - logScroll_.viewH);
            if (in.down & (BtnR | BtnZR)) logScroll_.scroll = std::min(logScroll_.maxScroll(), logScroll_.scroll + logScroll_.viewH);
            break;
        case Ctx::History:
            if (dy) historyList_.move(dy);
            if (in.down & (BtnL | BtnZL)) historyList_.move(-6);
            if (in.down & (BtnR | BtnZR)) historyList_.move(6);
            break;
        case Ctx::Editor:
            if (dy) editorList_.move(dy);
            break;
        case Ctx::Tabs: {
            if (in.down & (BtnL | BtnZL)) switchTab(-1);
            if (in.down & (BtnR | BtnZR)) switchTab(1);
            if (railFocus_) {
                if (dy) tab_ = Tab(std::max(0, std::min(2, int(tab_) + dy)));
                if (dx > 0) railFocus_ = false;
                if (dx > 0 && tab_ == Tab::Receive) receiveFocus_ = 0;
                break;
            }
            if (tab_ == Tab::Receive) {
                if (dx < 0) railFocus_ = true;
                else if (dy < 0 || dx > 0) receiveFocus_ = 1;
                else if (dy > 0) receiveFocus_ = 0;
            } else if (tab_ == Tab::Send) {
                // Left from the first column returns to the tabs.
                if (dx < 0 && (sendRow_ != 0 || sendCol_ == 0)) {
                    railFocus_ = true;
                    break;
                }
                bool hasSelection = !selection_.empty();
                int firstDevice = hasSelection ? 2 : 1;
                int rows = firstDevice + int(devices_.size());
                if (dy) {
                    sendRow_ = std::max(0, std::min(rows - 1, sendRow_ + dy));
                    if (sendRow_ >= firstDevice) {
                        deviceList_.focus = sendRow_ - firstDevice;
                        deviceList_.reveal();
                    }
                }
                if (sendRow_ == 0 && dx) sendCol_ = std::max(0, std::min(3, sendCol_ + dx));
            } else if (tab_ == Tab::Settings) {
                if (dx < 0) railFocus_ = true;
                else if (dy) {
                    // Section headers can't be focused.
                    settingsList_.move(dy);
                    if (settingsRowAt(settingsList_.focus) < 0) settingsList_.move(dy);
                    if (settingsRowAt(settingsList_.focus) < 0) settingsList_.move(1);
                }
            }
            break;
        }
    }
}

void App::handleTouch(const Input& in) {
    if (in.touching) {
        if (!touchActive_) {
            touchActive_ = true;
            touchDragging_ = false;
            touchStartX_ = touchLastX_ = in.touchX;
            touchStartY_ = touchLastY_ = in.touchY;
            dragList_ = nullptr;
            for (auto it = scrollAreas_.rbegin(); it != scrollAreas_.rend(); ++it) {
                if (it->rect.contains(in.touchX, in.touchY)) {
                    dragList_ = it->list;
                    dragStartScroll_ = it->list->scroll;
                    break;
                }
            }
        } else {
            touchLastX_ = in.touchX;
            touchLastY_ = in.touchY;
            if (!touchDragging_ && (std::abs(in.touchY - touchStartY_) > 14 || std::abs(in.touchX - touchStartX_) > 14)) {
                touchDragging_ = true;
            }
            if (touchDragging_ && dragList_) {
                dragList_->scroll = std::max(0, std::min(dragList_->maxScroll(), dragStartScroll_ - (in.touchY - touchStartY_)));
            }
        }
        return;
    }
    if (!touchActive_) return;
    touchActive_ = false;
    if (touchDragging_) return;
    std::vector<Hit> hits = hits_;
    for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
        if (it->rect.contains(touchLastX_, touchLastY_)) {
            if (it->action) it->action();
            break;
        }
    }
}

void App::update(const Input& in, uint64_t nowMs) {
    now_ = nowMs;
    refreshSnapshots();
    handleTouch(in);
    refreshSnapshots();

    if (in.down) {
        for (auto& h : hints()) {
            uint32_t mask = buttonMask(h.button);
            if (mask && (in.down & mask)) {
                h.action();
                refreshSnapshots();
                break;
            }
        }
    }
    navigate(in);
    advanceMultiSend();

    if (context() == Ctx::SendProgress && outgoing_.state == ls::OutgoingState::NeedPin) {
        if (!pinPrompted_) {
            pinPrompted_ = true;
            std::string pin;
            const char* title = outgoing_.pinRejected ? tr("Wrong PIN. Try again") : tr("The receiver requires a PIN");
            if (services_.editText(title, "", pin, 32, false) && !pin.empty()) core_.submitPin(pin);
            else core_.cancelSend();
        }
    } else if (outgoing_.state != ls::OutgoingState::NeedPin) {
        pinPrompted_ = false;
    }
}

} // namespace ui
