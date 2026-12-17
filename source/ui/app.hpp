#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core.hpp"
#include "font.hpp"
#include "gfx.hpp"
#include "i18n.hpp"
#include "input.hpp"
#include "json.hpp"
#include "nro.hpp"
#include "title_lookup.hpp"
#include "updater.hpp"
#include "thumbs.hpp"
#include "widgets.hpp"

#ifndef APP_VERSION_STRING
#define APP_VERSION_STRING "dev"
#endif

namespace ui {

// NACP title used to recognize LocalSend NX builds in received .nro files.
constexpr const char* kAppTitle = "LocalSend NX";

constexpr int kScreenW = 1280;
constexpr int kScreenH = 720;
constexpr int kRailW = 248;
constexpr int kHintH = 56;
constexpr int kContentX = kRailW;
constexpr int kContentW = kScreenW - kRailW;
constexpr int kContentH = kScreenH - kHintH;
constexpr int kMargin = 40;

class App {
public:
    enum class Tab { Receive, Send, Settings };
    // Files picks files and folders to send, Folders only folders, SaveFolder the receive folder.
    enum class BrowserMode { Files, Folders, SaveFolder };

    App(ls::Core& core, Font& font, Services& services);

    bool loadAssets(const std::string& dir);
    void update(const Input& in, uint64_t nowMs);
    void render(Canvas& c);

    bool exitRequested() const { return exit_; }
    bool transferActive() const;

    // Used by the desktop preview to stage screens.
    void setTab(Tab t) { tab_ = t; }
    void openBrowser(const std::string& path, BrowserMode mode = BrowserMode::Files);
    const ls::Updater::Status& updateStatus() const { return update_; }
    void openAlbum();
    void addSelection(const ls::SendItem& item);
    void setNow(uint64_t nowMs) { now_ = nowMs; }

private:
    enum class Ctx {
        Tabs, IncomingRequest, ReceiveProgress, SendProgress, Message, Share, WebReceive, Browser, Album, History, Log, Editor,
        UpdatePrompt, PackagePrompt, PackageInstall, DowngradeQuestion, WhatsNew, TrustedBrowsers,
    };

    struct Hint {
        char button;
        std::string label;
        std::function<void()> action;
    };

    struct ListView {
        int focus = 0;
        int scroll = 0;
        int count = 0;
        int rowH = 1;
        int viewH = 0;
        // Called while rendering; keeps focus and scroll in range.
        void layout(int count, int rowH, int viewH);
        void move(int delta);
        void reveal();
        int maxScroll() const;
    };

    struct Hit {
        Rect rect;
        std::function<void()> action;
    };

    struct ScrollArea {
        Rect rect;
        ListView* list;
    };

    struct BrowserEntry {
        std::string name;
        std::string path;
        bool dir = false;
        uint64_t size = 0;
    };

    struct AlbumItem {
        std::string path;
        int64_t stamp = 0;  // YYYYMMDDhhmmss
        int day = 0;        // YYYYMMDD
        bool video = false;
    };

    // A date header (count == 0) or a row of up to kAlbumCols tiles.
    struct AlbumRow {
        int day = 0;
        int first = 0;
        int count = 0;
        int y = 0;
        int h = 0;
    };

    struct SelectionInfo {
        ls::SendItem item;
        std::string label;
        uint64_t size = 0;
        bool dir = false;
    };

    Ctx context() const;
    void refreshSnapshots();
    std::vector<Hint> hints();
    void navigate(const Input& in);

    // Actions
    void switchTab(int delta);
    void setQuickSave(ls::QuickSave mode);
    static std::string languageLabel(const std::string& code);
    void refreshDevices();
    void enterText();
    void addDeviceByIp();
    void showTroubleshoot();
    void sendTo(const ls::Device& device);
    // Sending to several devices, one after another.
    static std::string deviceKey(const ls::Device& d);
    bool isMarked(const ls::Device& d) const;
    void toggleMark(const ls::Device& d);
    void sendToMarked();
    void advanceMultiSend();
    void activateSendFocus();
    void activateSetting(int row);
    void toast(const std::string& text);
    void loadDirectory(const std::string& path);
    void browserActivate();
    void browserToggle(const BrowserEntry& e);
    void browserBack();
    void selectCurrentFolder();
    void chooseSaveFolder();
    void createFolder();
    bool isSelected(const std::string& path) const;
    void removeSelection(size_t index);
    void dismissTransfer();
    void checkReceivedApps();
    void pollUpdater();
    void activateUpdate();
    void offerDownloadedUpdate();
    void openUpdateSetting();
    std::string updateStatusLabel() const;
    std::string trustedBrowsersLabel() const;
    bool updateWaiting() const;
    void renderUpdateNotice(Canvas& c);
    void acceptNroOffer();
    void skipNroOffer();

    // Rendering
    void renderRail(Canvas& c);
    void renderReceiveTab(Canvas& c);
    void renderSendTab(Canvas& c);
    void renderSettingsTab(Canvas& c);
    void renderIncomingRequest(Canvas& c);
    void renderProgress(Canvas& c, bool receiving);
    void renderMessage(Canvas& c);
    void renderWhatsNew(Canvas& c);
    void renderBrowser(Canvas& c);
    void renderEditor(Canvas& c);
    void renderAlbum(Canvas& c);
    void renderUpdatePrompt(Canvas& c);
    void renderHintBar(Canvas& c, const std::vector<Hint>& hints);
    void renderToast(Canvas& c);
    void renderScrim(Canvas& c);
    void renderDeviceCard(Canvas& c, const ls::Device& d, int x, int y, int w, int h, bool focused);
    void renderLogo(Canvas& c, int cx, int cy, int size);
    void hit(Rect r, std::function<void()> action);
    void scrollArea(Rect r, ListView& list);
    void handleTouch(const Input& in);
    Image& logo(int size);

    ls::Core& core_;
    Font& font_;
    Services& services_;
    uint64_t now_ = 0;
    bool exit_ = false;

    Image logo_;
    std::vector<std::pair<int, Image>> logoCache_;

    Tab tab_ = Tab::Receive;
    // True while the D-pad moves between tabs; false once a tab's content is entered.
    bool railFocus_ = true;
    int receiveFocus_ = 0;  // 0 = Receive via link, 1 = History

    // Receive tab logo, turning once every 15 seconds while discoverable.
    float logoAngle_ = 0;
    uint64_t logoTickMs_ = 0;
    // Send tab refresh icon spins while discovery is busy.
    uint64_t refreshSpinUntil_ = 0;

    // Snapshots of the core state, refreshed every frame.
    std::vector<ls::Device> devices_;
    ls::Incoming incoming_;
    ls::Outgoing outgoing_;
    ls::Settings settings_;
    ls::NetworkStatus network_;
    ls::DeviceInfo self_;
    std::deque<ls::ReceivedMessage> messages_;
    ListView messageScroll_;

    // Send tab
    std::vector<SelectionInfo> selection_;
    int sendRow_ = 0;   // 0 = options, 1 = selection card (when present), then devices
    int sendCol_ = 0;
    ListView deviceList_;
    std::vector<std::string> marked_;  // device keys
    std::vector<ls::Device> multiQueue_;
    int multiTotal_ = 0;  // non-zero while a multi-device send runs
    int multiSent_ = 0;
    uint64_t multiRevision_ = 0;

    // Settings tab
    ListView settingsList_;
    enum SettingsRow {
        RowAlias, RowLanguage, RowDiscoverable, RowQuickSave, RowQuickSaveFavorites, RowRequirePin, RowPin, RowSaveDir, RowSaveSubfolder, RowLookupTitles, RowTrustedBrowsers, RowPort,
        RowEncryption, RowMulticast, RowDebugLog, RowUpdate, RowCheckUpdates, RowWhatsNew, RowViewLog, RowTroubleshoot, RowDevice, RowIp, RowFingerprint, RowVersion,
    };
    // The setting at each position of the Settings list, -1 for section headers. Filled while rendering.
    std::vector<int> settingsRows_;
    int settingsRowAt(int index) const {
        return index >= 0 && index < int(settingsRows_.size()) ? settingsRows_[index] : -1;
    }

    // Incoming request dialog
    int requestButton_ = 1;
    uint64_t requestRevision_ = 0;
    // Requests with .nsp packages ask whether to install them as they arrive. With only packages that's
    // the request itself; with other files too it's a second step after Accept, which has no Decline.
    size_t requestPackages() const;
    bool packageRequest() const;
    bool packageChoiceHasDecline() const;
    void decidePackages(bool install);
    void requestActivate();
    void renderPackageRequest(Canvas& c);
    int requestStage_ = 0;            // 1 = choosing what happens to the packages, after Accept
    bool requestTrust_ = false;       // "Always accept" was chosen for a browser
    bool requestOnStorage_ = false;   // the "Install to" row has focus rather than the buttons
    // What is known about each package of the transfer: from its name before it arrives, then from its content.
    struct PackagePreview {
        std::string name;
        nsp::PackageInfo info;  // without the icon, which is decoded into the images
        Image icon, smallIcon;
        // Where the title came from; better sources replace worse ones.
        enum class Source { FileName, Online, Console, Package } source = Source::FileName;
        uint64_t applicationId = 0;
        bool lookingUp = false;   // waiting for api.nlib.cc
    };
    std::vector<PackagePreview> previews_;
    const PackagePreview* preview(const std::string& fileName) const;
    void updatePreview(nsp::PackageInfo info, PackagePreview::Source source);
    void pollTitleLookups();
    std::shared_ptr<ls::TitleLookup> titles_;
    bool storageFreeKnown_[2] = {};
    uint64_t storageFree_[2] = {};    // SD card, then system memory
    // A package installing as it arrives.
    nsp::InstallStatus stream_;
    void renderDowngradeQuestion(Canvas& c);

    // Offer to update when a received transfer contains a LocalSend NX .nro
    uint64_t updateCheckedRevision_ = 0;
    // A received .nro that can update LocalSend NX itself, update an installed app, or be installed.
    struct NroOffer {
        enum class Kind { Self, Update, Install } kind = Kind::Install;
        std::string path;
        std::string target;
        nro::Info info;
        std::string installedVersion;
        std::string sender;
        Image icon;
    };
    std::deque<NroOffer> nroOffers_;

    // Received .nsp packages, installed with services_.packageInstaller().
    struct PackageOffer {
        std::string path;
        std::string sender;
        uint64_t size = 0;
        bool inspecting = false, inspected = false;
        nsp::PackageInfo info;  // without the icon, which is decoded into `icon`
        Image icon;
    };
    std::string packageTitle(const PackageOffer& offer) const;
    std::string packageKind(const PackageOffer& offer) const;
    std::string packageKind(const nsp::PackageInfo& info) const;
    void offerPackage(const std::string& path, const std::string& sender);
    void acceptPackageOffer();
    void startPackageInstall(bool allowDowngrade);
    void pollPackageInstall();
    void packageInstallHints(std::vector<Hint>& h);
    void renderPackagePrompt(Canvas& c);
    void renderPackageInstall(Canvas& c);
    std::deque<PackageOffer> packageOffers_;
    int packageButton_ = 2;  // 0 = Not now, 1 = System memory, 2 = SD card
    PackageOffer installing_;
    nsp::Storage installStorage_ = nsp::Storage::SdCard;
    nsp::InstallStatus install_;
    bool installOpen_ = false;  // shown while installing, and after a failure until dismissed
    int installButton_ = 0;     // after "a newer version is installed": 0 = Cancel, 1 = Install anyway
    uint64_t installStartedMs_ = 0;

    std::unique_ptr<ls::Updater> updater_;
    ls::Updater::Status update_;
    bool autoChecked_ = false;
    bool updateManual_ = false;   // started from Settings, so results are reported
    uint64_t noticeUntil_ = 0;    // the "update available" card
    int updateButton_ = 1;

    // Progress pages
    ListView progressList_;
    bool pinPrompted_ = false;

    // File browser
    bool browserOpen_ = false;
    BrowserMode browserMode_ = BrowserMode::Files;
    std::string browserPath_;
    std::string lastBrowserPath_ = "";
    std::vector<BrowserEntry> entries_;
    ListView browserList_;
    std::string browserError_;

    // Album explorer, limited to the console's Album folder.
    void loadAlbum();
    int albumRowOf(int index) const;
    void albumMove(int dx, int dy);
    void albumReveal();
    void albumToggle(int index);
    void albumToggleDay(int day);
    bool albumDaySelected(int day) const;
    void albumHints(std::vector<Hint>& h);
    bool albumOpen_ = false;
    std::vector<AlbumItem> album_;
    std::vector<AlbumRow> albumRows_;
    int albumFocus_ = 0;
    ListView albumScroll_;  // scroll position in pixels
    std::unique_ptr<ThumbnailCache> thumbs_;
    std::unique_ptr<ThumbnailCache> iconThumbs_;
    // A small preview for images, the icon otherwise.
    void drawFileThumb(Canvas& c, const std::string& path, Icon icon, int cx, int cy, Color color);

    // History of received files and messages
    void openHistory();
    void historyActivate();
    void historyHints(std::vector<Hint>& h);
    bool isPackage(const ls::HistoryEntry& e) const;
    void renderHistory(Canvas& c);
    bool historyOpen_ = false;
    std::vector<ls::HistoryEntry> history_;
    std::vector<bool> historyExists_;
    ListView historyList_;
    uint64_t clearHistoryUntil_ = 0;

    // Share via link, and receiving from a browser
    void shareSelection();
    const ls::ShareVisitor* pendingVisitor() const;
    void drawQr(Canvas& c, const std::string& text, int x, int y, int maxSize);
    void renderWebPanel(Canvas& c, const std::string& title, const std::string& body, int& yOut);
    void renderShare(Canvas& c);
    void renderWebReceive(Canvas& c);
    void shareHints(std::vector<Hint>& h);

    // What's new: release notes from romfs:/whatsnew.json, shown once after an update.
    void loadWhatsNew(const std::string& dir);
    void openWhatsNew(const std::string& fromVersion);
    void closeWhatsNew();
    std::string version_;
    json::Value notes_;              // {"0.4.0": [{"icon", "title": {lang: text}, "text": {lang: text}}]}
    std::vector<std::string> notesShown_;  // versions in the open dialog, newest first
    std::string notesFrom_;          // the version updated from, empty when opened from Settings
    bool whatsNewOpen_ = false;
    ListView whatsNewScroll_;
    ls::Share share_;
    int visitorButton_ = 1;
    bool webReceiveOpen_ = false;
    std::string qrText_;
    std::vector<bool> qrModules_;
    int qrSize_ = 0;

    // Trusted browsers, with the last row forgetting all of them
    void openTrustedBrowsers();
    void trustedActivate();
    void forgetTrusted();
    void trustedHints(std::vector<Hint>& h);
    void renderTrustedBrowsers(Canvas& c);
    bool trustedOpen_ = false;
    ListView trustedList_;
    int trustedConfirm_ = -1;  // the row whose "Forget?" dialog is open
    int trustedButton_ = 1;    // 0 = Cancel, 1 = Forget

    // Log viewer
    void openLog();
    void renderLog(Canvas& c);
    bool logOpen_ = false;
    std::vector<std::string> logLines_;
    std::vector<std::string> logWrapped_;
    ListView logScroll_;

    // Selection editor
    bool editorOpen_ = false;
    ListView editorList_;

    // Toast
    std::string toast_;
    uint64_t toastUntil_ = 0;

    // Touch
    // Built while rendering a frame and used for touch input on the next update.
    std::vector<Hit> hits_;
    std::vector<ScrollArea> scrollAreas_;
    bool touchActive_ = false;
    bool touchDragging_ = false;
    int touchStartX_ = 0, touchStartY_ = 0, touchLastX_ = 0, touchLastY_ = 0;
    ListView* dragList_ = nullptr;
    int dragStartScroll_ = 0;
};

} // namespace ui
