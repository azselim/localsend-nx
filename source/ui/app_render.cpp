#include <algorithm>
#include <cmath>

#include "app.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

void App::hit(Rect r, std::function<void()> action) {
    hits_.push_back({r, std::move(action)});
}

void App::scrollArea(Rect r, ListView& list) {
    scrollAreas_.push_back({r, &list});
}

void App::renderLogo(Canvas& c, int cx, int cy, int size) {
    if (logo_.empty()) {
        c.fillCircle(float(cx), float(cy), float(size) * 0.22f, theme::primary);
        c.strokeCircle(float(cx), float(cy), float(size) * 0.42f, float(size) * 0.08f, theme::primary);
        return;
    }
    Image& img = logo(size);
    c.drawImageRotated(img, float(cx), float(cy), logoAngle_);
}

void App::render(Canvas& c) {
    hits_.clear();
    scrollAreas_.clear();
    if (iconThumbs_) iconThumbs_->beginFrame();
    c.clear(theme::bg);

    renderRail(c);
    Ctx ctx = context();
    switch (tab_) {
        case Tab::Receive: renderReceiveTab(c); break;
        case Tab::Send: renderSendTab(c); break;
        case Tab::Settings: renderSettingsTab(c); break;
    }

    switch (ctx) {
        case Ctx::Tabs: break;
        case Ctx::IncomingRequest:
            if (packageRequest()) renderPackageRequest(c);
            else renderIncomingRequest(c);
            break;
        case Ctx::DowngradeQuestion:
            renderProgress(c, true);
            renderDowngradeQuestion(c);
            break;
        case Ctx::ReceiveProgress: renderProgress(c, true); break;
        case Ctx::SendProgress: renderProgress(c, false); break;
        case Ctx::Message: renderMessage(c); break;
        case Ctx::WhatsNew: renderWhatsNew(c); break;
        case Ctx::Browser: renderBrowser(c); break;
        case Ctx::Album: renderAlbum(c); break;
        case Ctx::History: renderHistory(c); break;
        case Ctx::TrustedBrowsers: renderTrustedBrowsers(c); break;
        case Ctx::Log: renderLog(c); break;
        case Ctx::Share: renderShare(c); break;
        case Ctx::WebReceive: renderWebReceive(c); break;
        case Ctx::Editor: renderEditor(c); break;
        case Ctx::UpdatePrompt:
            if (incoming_.state != ls::IncomingState::Idle) renderProgress(c, true);
            renderUpdatePrompt(c);
            break;
        case Ctx::PackagePrompt:
            if (incoming_.state != ls::IncomingState::Idle) renderProgress(c, true);
            renderPackagePrompt(c);
            break;
        case Ctx::PackageInstall:
            if (incoming_.state != ls::IncomingState::Idle) renderProgress(c, true);
            renderPackageInstall(c);
            break;
    }

    if (ctx == Ctx::Tabs) renderUpdateNotice(c);
    renderHintBar(c, hints());
    renderToast(c);
}

void App::renderUpdateNotice(Canvas& c) {
    if (now_ >= noticeUntil_ || !updateWaiting() || tab_ == Tab::Settings) return;
    std::string title = tr("Update available");
    std::string detail = util::format(tr("LocalSend NX %s. Open Settings to install."), update_.latest.c_str());
    int w = std::max(font_.measure(title, 20, true), font_.measure(detail, 17)) + 92, h = 70;
    int x = kContentX + (kContentW - w) / 2, y = 22;
    c.fillRoundRect(x, y, w, h, 18, theme::surfaceHigh);
    c.fillCircle(float(x + 36), float(y + h / 2), 18, theme::primaryContainer);
    drawIcon(c, Icon::Up, float(x + 36), float(y + h / 2), 22, theme::onPrimaryContainer);
    font_.draw(c, x + 66, y + 12, title, 20, theme::text, true);
    font_.draw(c, x + 66, y + 40, detail, 17, theme::textDim);
    hit(Rect{x, y, w, h}, [this] { openUpdateSetting(); });
}

void App::renderScrim(Canvas& c) {
    c.fillRect(0, 0, kScreenW, kScreenH, theme::scrim);
    hit(Rect{0, 0, kScreenW, kScreenH}, nullptr);
}

void App::renderRail(Canvas& c) {
    c.fillRect(0, 0, kRailW, kContentH, theme::rail);
    font_.drawCentered(c, kRailW / 2, 26, "LocalSend NX", 30, theme::text, true);
    font_.drawCentered(c, kRailW / 2, 68, tr("Unofficial"), 16, theme::textFaint);

    struct Item {
        const char* label;
        Icon icon;
        Tab tab;
    };
    const Item items[] = {{tr("Receive"), Icon::Receive, Tab::Receive}, {tr("Send"), Icon::Send, Tab::Send}, {tr("Settings"), Icon::Settings, Tab::Settings}};
    for (int i = 0; i < 3; i++) {
        int y = 124 + i * 68;
        bool selected = tab_ == items[i].tab;
        if (selected) c.fillRoundRect(16, y, kRailW - 32, 56, 28, theme::primaryContainer);
        if (selected && railFocus_ && context() == Ctx::Tabs) drawFocusRing(c, 16, y, kRailW - 32, 56, 28);
        Color fg = selected ? theme::onPrimaryContainer : theme::textDim;
        drawIcon(c, items[i].icon, 56, float(y + 28), 30, fg);
        int labelW = font_.draw(c, 88, y + 28 - font_.lineHeight(24) / 2, items[i].label, 24, fg, selected);
        if (items[i].tab == Tab::Settings && updateWaiting()) c.fillCircle(float(88 + labelW + 12), float(y + 18), 5, theme::primary);
        Tab tab = items[i].tab;
        hit(Rect{16, y, kRailW - 32, 56}, [this, tab] {
            tab_ = tab;
            railFocus_ = true;
        });
    }

    font_.draw(c, 28, kContentH - 78, self_.alias, 19, theme::textDim, true, kRailW - 48);
    std::string where = network_.ip.empty() ? tr("Offline") : network_.ip + ":" + std::to_string(settings_.port);
    font_.draw(c, 28, kContentH - 50, where, 17, theme::textFaint, false, kRailW - 48);
}

void App::renderReceiveTab(Canvas& c) {
    int cx = kContentX + kContentW / 2;
    bool busy = incoming_.state == ls::IncomingState::Receiving;
    bool ready = network_.serverRunning && !network_.ip.empty();
    // Gaps longer than a few frames mean the tab was hidden, which pauses the rotation.
    if (ready && logoTickMs_ != 0 && now_ - logoTickMs_ < 200) {
        logoAngle_ = std::fmod(logoAngle_ + 2.0f * kPi * float(now_ - logoTickMs_) / 15000.0f, 2.0f * kPi);
    }
    logoTickMs_ = now_;

    bool contentFocus = !railFocus_ && context() == Ctx::Tabs;
    int hh = 52, hw = font_.measure(tr("History"), 22) + 78, hx = kContentX + kContentW - kMargin - hw, hy = 22;
    c.fillRoundRect(hx, hy, hw, hh, hh / 2, theme::surface);
    drawIcon(c, Icon::History, float(hx + 30), float(hy + hh / 2), 28, theme::textDim);
    font_.draw(c, hx + 52, hy + hh / 2 - font_.lineHeight(22) / 2, tr("History"), 22, theme::text);
    if (contentFocus && receiveFocus_ == 1) drawFocusRing(c, hx, hy, hw, hh, hh / 2);
    hit(Rect{hx, hy, hw, hh}, [this] { openHistory(); });

    renderLogo(c, cx, 220, 220);
    if (busy) drawSpinner(c, float(cx), 220, 128, 5, now_, theme::primary);

    font_.drawCentered(c, cx, 352, self_.alias, 50, theme::text, true, kContentW - 2 * kMargin);
    if (!network_.ip.empty()) font_.drawCentered(c, cx, 420, "#" + util::ipSuffix(network_.ip), 30, theme::textDim);

    // Only a problem gets a line here; when all is well the spinning logo says it.
    // The link button is centered in the space left below the name, or below the warning when there is one.
    int freeTop = 420 + font_.lineHeight(30);
    if (!ready) {
        std::string warning = !network_.serverRunning
                                  ? tr("Cannot receive: ") + (network_.serverError.empty() ? std::string(tr("server stopped")) : network_.serverError)
                                  : std::string(tr("Connect to Wi-Fi to receive files"));
        int maxW = kContentW - 2 * kMargin - 80;
        int ww = std::min(font_.measure(warning, 19), maxW) + 72, wx = cx - ww / 2, wy = 460;
        c.fillRoundRect(wx, wy, ww, 40, 20, withAlpha(theme::danger, 40));
        c.fillCircle(float(wx + 26), float(wy + 20), 10, theme::danger);
        font_.drawCentered(c, wx + 26, wy + 20 - font_.lineHeight(15) / 2, "!", 15, theme::bg, true);
        font_.draw(c, wx + 46, wy + 20 - font_.lineHeight(19) / 2, warning, 19, theme::danger, false, maxW);
        freeTop = wy + 40;
    }

    int lw = font_.measure(tr("Receive via link"), 24) + 104, lh = 66, lx = cx - lw / 2;
    int linkY = (freeTop + kContentH - lh) / 2;
    c.fillRoundRect(lx, linkY, lw, lh, lh / 2, theme::outline);
    c.fillRoundRect(lx + 2, linkY + 2, lw - 4, lh - 4, lh / 2 - 2, theme::bg);
    drawIcon(c, Icon::Web, float(lx + 42), float(linkY + lh / 2), 30, theme::primary);
    font_.draw(c, lx + 72, linkY + lh / 2 - font_.lineHeight(24) / 2, tr("Receive via link"), 24, theme::primary);
    if (contentFocus && receiveFocus_ == 0) drawFocusRing(c, lx, linkY, lw, lh, lh / 2);
    hit(Rect{lx, linkY, lw, lh}, [this] { webReceiveOpen_ = true; });
}

void App::renderDeviceCard(Canvas& c, const ls::Device& d, int x, int y, int w, int h, bool focused) {
    c.fillRoundRect(x, y, w, h, 18, focused ? theme::surfaceHigh : theme::surface);
    if (focused) drawFocusRing(c, x, y, w, h, 18);
    float icx = float(x + 46), icy = float(y + h / 2);
    c.fillCircle(icx, icy, 28, d.online ? theme::primaryContainer : theme::surfaceHigh);
    drawIcon(c, deviceIcon(d.info.deviceType), icx, icy, 34, d.online ? theme::onPrimaryContainer : theme::textFaint);
    font_.draw(c, x + 92, y + 12, d.info.alias, 24, d.online ? theme::text : theme::textDim, true, w - 240);

    float hx = float(x + w - 44), hy = float(y + h / 2);
    if (d.favorite) drawIcon(c, Icon::Heart, hx, hy, 30, theme::danger);
    else drawIcon(c, Icon::HeartOutline, hx, hy, 30, theme::textFaint);
    ls::Device dev = d;
    hit(Rect{x + w - 80, y, 80, h}, [this, dev] {
        core_.setFavorite(dev, !dev.favorite);
        toast(dev.favorite ? util::format(tr("%s removed from favorites"), dev.info.alias.c_str()) : util::format(tr("%s added to favorites"), dev.info.alias.c_str()));
    });
    // Mark for sending to several devices at once.
    bool marked = isMarked(d);
    if (marked || focused || !marked_.empty()) drawCheckCircle(c, float(x + w - 104), hy, 14, marked);
    hit(Rect{x + w - 136, y, 56, h}, [this, dev] { toggleMark(dev); });

    int tx = x + 92, ty = y + 48;
    std::vector<std::string> tags = {"#" + util::ipSuffix(d.ip)};
    if (!d.info.deviceModel.empty()) tags.push_back(d.info.deviceModel);
    tags.push_back(d.online ? (d.info.https ? "HTTPS" : "HTTP") : tr("Not seen yet"));
    for (const auto& tag : tags) {
        int tw = font_.measure(tag, 16) + 20;
        c.fillRoundRect(tx, ty, tw, 26, 8, focused ? theme::outline : theme::surfaceHigh);
        font_.draw(c, tx + 10, ty + 13 - font_.lineHeight(16) / 2, tag, 16, theme::textDim);
        tx += tw + 8;
    }
}

void App::renderSendTab(Canvas& c) {
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;
    font_.draw(c, x0, 28, tr("Selection"), 22, theme::textDim);

    struct Option {
        const char* label;
        Icon icon;
    };
    const Option options[] = {{tr("File"), Icon::File}, {tr("Folder"), Icon::Folder}, {tr("Text"), Icon::Text}, {tr("Album"), Icon::Image}};
    for (int i = 0; i < 4; i++) {
        int ow = std::min(196, (w - 3 * 20) / 4), ox = x0 + i * (ow + 20), oy = 66, oh = 116;
        bool focused = !railFocus_ && sendRow_ == 0 && sendCol_ == i;
        c.fillRoundRect(ox, oy, ow, oh, 18, focused ? theme::surfaceHigh : theme::surface);
        if (focused) drawFocusRing(c, ox, oy, ow, oh, 18);
        drawIcon(c, options[i].icon, float(ox + ow / 2), float(oy + 44), 44, theme::primary);
        font_.drawCentered(c, ox + ow / 2, oy + 74, options[i].label, 22, theme::text);
        hit(Rect{ox, oy, ow, oh}, [this, i] {
            railFocus_ = false;
            sendRow_ = 0;
            sendCol_ = i;
            activateSendFocus();
        });
    }

    int y = 206;
    if (!selection_.empty()) {
        bool focused = !railFocus_ && sendRow_ == 1;
        int h = 92;
        c.fillRoundRect(x0, y, w, h, 18, focused ? theme::surfaceHigh : theme::surface);
        if (focused) drawFocusRing(c, x0, y, w, h, 18);
        uint64_t total = 0;
        int folders = 0;
        std::string names;
        for (const auto& s : selection_) {
            total += s.size;
            if (s.dir) folders++;
            if (!names.empty()) names += ", ";
            names += s.label;
        }
        std::string summary = util::format(selection_.size() == 1 ? tr("%zu item") : tr("%zu items"), selection_.size());
        if (total > 0) summary += "  \xC2\xB7  " + util::formatSize(total);
        if (folders > 0) summary += util::format(folders == 1 ? tr("  \xC2\xB7  %d folder") : tr("  \xC2\xB7  %d folders"), folders);
        // Edit and Share via link, as buttons for touch and with their controller buttons when focused.
        int ew = 34 + font_.measure(tr("Edit"), 20), sw = 34 + font_.measure(tr("Share link"), 20);
        int ex = x0 + w - 24 - ew, sx = ex - 28 - sw;
        font_.draw(c, x0 + 24, y + 14, summary, 24, theme::text, true, sx - x0 - 48);
        font_.draw(c, x0 + 24, y + 52, names, 19, theme::textDim, false, sx - x0 - 48);
        hit(Rect{x0, y, w, h}, [this] {
            editorOpen_ = true;
            editorList_ = ListView();
        });
        if (focused) drawButtonGlyph(c, font_, ex + 14, y + h / 2, 'A', 26);
        font_.draw(c, ex + 34, y + h / 2 - font_.lineHeight(20) / 2, tr("Edit"), 20, theme::textDim);
        if (focused) drawButtonGlyph(c, font_, sx + 14, y + h / 2, 'X', 26);
        else drawIcon(c, Icon::Web, float(sx + 14), float(y + h / 2), 24, theme::primary);
        font_.draw(c, sx + 34, y + h / 2 - font_.lineHeight(20) / 2, tr("Share link"), 20, theme::textDim);
        hit(Rect{sx, y, sw, h}, [this] { shareSelection(); });
        y += h + 26;
    } else {
        y += 4;
    }

    font_.draw(c, x0, y, tr("Nearby devices"), 22, theme::textDim);
    // Like the official app, the icon turns backwards once every 2 seconds while searching.
    bool searching = core_.scanning() || now_ < refreshSpinUntil_;
    float spin = searching ? -2.0f * kPi * float(now_ % 2000) / 2000.0f : 0.0f;
    int bw = font_.measure(tr("Refresh"), 18) + 58, bx = x0 + w - bw;
    c.fillRoundRect(bx, y - 4, bw, 36, 18, theme::surface);
    drawIcon(c, Icon::Refresh, float(bx + 22), float(y + 14), 22, theme::primary, spin);
    font_.draw(c, bx + 40, y + 14 - font_.lineHeight(18) / 2, tr("Refresh"), 18, theme::text);
    hit(Rect{bx, y - 4, bw, 36}, [this] { refreshDevices(); });
    int aw = font_.measure(tr("Add by IP"), 18) + 60, ax = bx - aw - 12;
    c.fillRoundRect(ax, y - 4, aw, 36, 18, theme::surface);
    drawButtonGlyph(c, font_, ax + 22, y + 14, '-', 22);
    font_.draw(c, ax + 42, y + 14 - font_.lineHeight(18) / 2, tr("Add by IP"), 18, theme::text);
    hit(Rect{ax, y - 4, aw, 36}, [this] { addDeviceByIp(); });
    if (!marked_.empty()) {
        std::string label = util::format(marked_.size() == 1 ? tr("Send to %zu device") : tr("Send to %zu devices"), marked_.size());
        int mw = font_.measure(label, 18, true) + 54, mx = ax - mw - 12;
        c.fillRoundRect(mx, y - 4, mw, 36, 18, theme::primary);
        drawIcon(c, Icon::Send, float(mx + 22), float(y + 14), 20, theme::onPrimary);
        font_.draw(c, mx + 38, y + 14 - font_.lineHeight(18) / 2, label, 18, theme::onPrimary, true);
        hit(Rect{mx, y - 4, mw, 36}, [this] { sendToMarked(); });
    }

    int listY = y + 44, listH = kContentH - listY - 12;
    int rowH = 92;
    int firstDevice = selection_.empty() ? 1 : 2;
    deviceList_.layout(int(devices_.size()), rowH, listH);
    if (sendRow_ >= firstDevice + int(devices_.size())) sendRow_ = firstDevice + int(devices_.size()) - 1;
    if (sendRow_ < 0) sendRow_ = 0;
    if (devices_.empty()) {
        int cy = listY + 40;
        font_.drawCentered(c, x0 + w / 2, cy, tr("No devices found yet"), 24, theme::text);
        auto lines = font_.wrap(tr("Open LocalSend on the other device and make sure both are on the same Wi-Fi network. "
                                "Press Y to search again, X for help, or \xE2\x88\x92 to add a device by its IP address."),
                                19, w - 160);
        for (size_t i = 0; i < lines.size(); i++) {
            font_.drawCentered(c, x0 + w / 2, cy + 44 + int(i) * 26, lines[i], 19, theme::textDim);
        }
        return;
    }
    c.pushClip(Rect{kContentX, listY - 6, kContentW, listH + 12});
    scrollArea(Rect{x0, listY, w, listH}, deviceList_);
    for (size_t i = 0; i < devices_.size(); i++) {
        int ry = listY + int(i) * rowH - deviceList_.scroll;
        if (ry + rowH < listY - 6 || ry > listY + listH) continue;
        bool focused = !railFocus_ && sendRow_ == firstDevice + int(i);
        ls::Device dev = devices_[i];
        int row = firstDevice + int(i);
        hit(Rect{x0, std::max(ry, listY), w, rowH - 12}, [this, dev, row, i] {
            railFocus_ = false;
            sendRow_ = row;
            deviceList_.focus = int(i);
            if (!marked_.empty()) toggleMark(dev);
            else sendTo(dev);
        });
        renderDeviceCard(c, devices_[i], x0, ry, w, rowH - 12, focused);
    }
    c.popClip();
}

void App::renderSettingsTab(Canvas& c) {
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;
    font_.draw(c, x0, 26, tr("Settings"), 34, theme::text, true);

    struct Row {
        int id;
        std::string label;
        std::string value;
        int toggle; // -1 none, 0 off, 1 on
        bool info;  // read-only, drawn dimmed
    };
    struct Section {
        const char* title;
        std::vector<Row> rows;
    };
    std::string fp = self_.fingerprint.size() > 16 ? self_.fingerprint.substr(0, 16) + "\xE2\x80\xA6" : self_.fingerprint;
    // Grouped like the official app's settings.
    std::vector<Section> sections = {
        {tr("General"), {
            {RowLanguage, tr("Language"), languageLabel(settings_.language), -1, false},
        }},
        {tr("Receive"), {
            {RowQuickSave, tr("Quick Save"), "", settings_.quickSave == ls::QuickSave::On ? 1 : 0, false},
            {RowQuickSaveFavorites, tr("Quick Save for \"Favorites\""), "", settings_.quickSave == ls::QuickSave::Favorites ? 1 : 0, false},
            {RowTrustedBrowsers, tr("Trusted browsers"), trustedBrowsersLabel(), -1, false},
            {RowRequirePin, tr("Require PIN"), "", settings_.requirePin ? 1 : 0, false},
            {RowPin, tr("PIN"), settings_.pin.empty() ? tr("Not set") : std::string(settings_.pin.size(), '*'), -1, false},
            {RowSaveDir, tr("Save to folder"), settings_.saveDir, -1, false},
            {RowSaveSubfolder, tr("Subfolders"), settings_.saveSubfolder == "sender" ? tr("By sender") : settings_.saveSubfolder == "date" ? tr("By date") : tr("None"), -1, false},
            {RowLookupTitles, tr("Look up game info online"), "", settings_.lookupTitles ? 1 : 0, false},
        }},
        {tr("Network"), {
            {RowAlias, tr("Device name"), settings_.alias, -1, false},
            {RowDiscoverable, tr("Discoverable"), "", settings_.discoverable ? 1 : 0, false},
            {RowPort, tr("Port"), std::to_string(settings_.port), -1, false},
            {RowEncryption, tr("Encryption (HTTPS)"), "", settings_.encryption ? 1 : 0, false},
            {RowMulticast, tr("Multicast address"), settings_.multicastGroup, -1, false},
        }},
        {tr("Troubleshooting"), {
            {RowTroubleshoot, tr("Help finding devices"), "", -1, false},
            {RowDebugLog, tr("Save log to file"), "", settings_.debugLog ? 1 : 0, false},
            {RowViewLog, tr("View log"), "", -1, false},
        }},
        {tr("About"), {
            {RowUpdate, tr("Software update"), updateStatusLabel(), -1, false},
            {RowCheckUpdates, tr("Check for updates automatically"), "", settings_.checkUpdates ? 1 : 0, false},
            {RowWhatsNew, tr("What's new"), "", -1, false},
            {RowDevice, tr("Device"), self_.deviceModel + "  \xC2\xB7  " + ls::deviceTypeName(self_.deviceType), -1, true},
            {RowIp, tr("IP address"), network_.ip.empty() ? tr("Not connected") : network_.ip, -1, true},
            {RowFingerprint, tr("Fingerprint"), fp, -1, true},
            {RowVersion, tr("Version"), "localsend-nx " APP_VERSION_STRING "  \xC2\xB7  protocol " + std::string(ls::kProtocolVersion), -1, true},
        }},
    };

    // Headers take a list position too, so the list scrolls them into view with their rows.
    settingsRows_.clear();
    std::vector<const Row*> items;
    std::vector<const char*> titles;
    for (const auto& s : sections) {
        settingsRows_.push_back(-1);
        items.push_back(nullptr);
        titles.push_back(s.title);
        for (const auto& r : s.rows) {
            settingsRows_.push_back(r.id);
            items.push_back(&r);
            titles.push_back(nullptr);
        }
    }

    int listY = 84, listH = kContentH - listY - 8, rowH = 60;
    if (settingsRowAt(settingsList_.focus) < 0) settingsList_.focus++;
    settingsList_.layout(int(items.size()), rowH, listH);
    // Keep the header above the first row of a section in view.
    if (settingsRowAt(settingsList_.focus - 1) < 0) settingsList_.scroll = std::min(settingsList_.scroll, (settingsList_.focus - 1) * rowH);
    scrollArea(Rect{x0, listY, w, listH}, settingsList_);
    c.pushClip(Rect{kContentX, listY, kContentW, listH});

    int index = 0;
    for (const auto& s : sections) {
        int top = listY + index * rowH - settingsList_.scroll;
        int n = int(s.rows.size());
        font_.draw(c, x0 + 4, top + rowH - 8 - font_.lineHeight(20), s.title, 20, theme::text, true);
        c.fillRoundRect(x0, top + rowH, w, n * rowH + 8, 16, theme::surface);
        index += 1 + n;
    }

    for (size_t i = 0; i < items.size(); i++) {
        if (!items[i]) continue;
        const Row& r = *items[i];
        int y = listY + int(i) * rowH - settingsList_.scroll + 4;
        if (y + rowH < listY || y > listY + listH) continue;
        bool focused = !railFocus_ && settingsList_.focus == int(i);
        if (focused) {
            c.fillRoundRect(x0 + 6, y + 2, w - 12, rowH - 4, 12, theme::surfaceHigh);
            drawFocusRing(c, x0 + 6, y + 2, w - 12, rowH - 4, 12);
        }
        font_.draw(c, x0 + 26, y + rowH / 2 - font_.lineHeight(21) / 2, r.label, 21, r.info ? theme::textDim : theme::text);
        if (r.toggle >= 0) {
            drawToggle(c, x0 + w - 86, y + rowH / 2 - 16, r.toggle == 1, focused);
        } else {
            std::string v = font_.ellipsize(r.value, 20, w / 2);
            bool highlight = r.id == RowUpdate && updateWaiting();
            int vw = font_.drawRight(c, x0 + w - 26, y + rowH / 2 - font_.lineHeight(20) / 2, v, 20, highlight ? theme::primary : theme::textDim);
            if (highlight) c.fillCircle(float(x0 + w - 26 - vw - 14), float(y + rowH / 2), 5, theme::primary);
        }
        int pos = int(i), id = r.id;
        hit(Rect{x0, std::max(y, listY), w, rowH}, [this, pos, id] {
            railFocus_ = false;
            settingsList_.focus = pos;
            activateSetting(id);
        });
    }
    c.popClip();
}

void App::renderIncomingRequest(Canvas& c) {
    renderScrim(c);
    // The browser page asks where packages go, so the answer is shown here instead of asked afterwards.
    std::string destination;
    if (requestPackages() > 0) {
        switch (incoming_.packageChoice) {
            case ls::PackageChoice::Ask: break;
            case ls::PackageChoice::Save: destination = tr("Games are saved as files"); break;
            case ls::PackageChoice::InstallSdCard: destination = tr("Games install to the SD card"); break;
            case ls::PackageChoice::InstallSystem: destination = tr("Games install to system memory"); break;
        }
    }
    int w = 660, h = destination.empty() ? 470 : 510, x = (kScreenW - w) / 2, y = (kContentH - h) / 2 + 8;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);
    int cx = x + w / 2;
    c.fillCircle(float(cx), float(y + 64), 38, theme::primaryContainer);
    drawIcon(c, deviceIcon(incoming_.sender.deviceType), float(cx), float(y + 64), 46, theme::onPrimaryContainer);
    font_.drawCentered(c, cx, y + 112, incoming_.sender.alias, 30, theme::text, true, w - 60);
    std::string sub = "#" + util::ipSuffix(incoming_.senderIp);
    if (!incoming_.sender.deviceModel.empty()) sub += "  \xC2\xB7  " + incoming_.sender.deviceModel;
    font_.drawCentered(c, cx, y + 152, sub, 19, theme::textDim);

    ls::TransferTotals t = ls::totals(incoming_.files);
    std::string what = util::format(t.files == 1 ? tr("wants to send you %zu file (%s)") : tr("wants to send you %zu files (%s)"), t.files, util::formatSize(t.totalBytes).c_str());
    font_.drawCentered(c, cx, y + 192, what, 22, theme::text);

    int ly = y + 236;
    size_t shown = incoming_.files.size() > 4 ? 3 : incoming_.files.size();
    for (size_t i = 0; i < shown; i++) {
        const auto& f = incoming_.files[i];
        const PackagePreview* p = nsp::isPackageName(f.dto.fileName) ? preview(f.dto.fileName) : nullptr;
        bool titled = p && !p->info.title.empty();
        drawIcon(c, titled ? Icon::Install : fileIcon(f.dto.fileType), float(x + 56), float(ly + 14), 24, theme::textDim);
        font_.draw(c, x + 80, ly, titled ? p->info.title : f.dto.fileName, 19, theme::text, false, w - 240);
        font_.drawRight(c, x + w - 48, ly, util::formatSize(f.dto.size), 19, theme::textDim);
        ly += 30;
    }
    if (incoming_.files.size() > shown) {
        font_.draw(c, x + 80, ly, util::format(tr("and %zu more"), incoming_.files.size() - shown), 19, theme::textFaint);
    }

    int bh = 58, by = y + h - bh - 28;
    if (!destination.empty()) {
        drawIcon(c, Icon::Install, float(cx - font_.measure(destination, 19) / 2 - 18), float(by - 40 + font_.lineHeight(19) / 2), 22, theme::primary);
        font_.drawCentered(c, cx + 12, by - 40, destination, 19, theme::textDim);
    }
    // A browser can also be trusted, so it isn't asked about again.
    std::vector<const char*> labels = {tr("Decline"), tr("Accept")};
    if (incoming_.canTrust) labels.push_back(tr("Always accept"));
    int count = int(labels.size()), gap = count == 3 ? 14 : 24, bw = count == 3 ? 190 : 220;
    int bx = cx - (count * bw + (count - 1) * gap) / 2;
    for (int i = 0; i < count; i++) {
        int px = bx + i * (bw + gap);
        bool main = i == 1;
        c.fillRoundRect(px, by, bw, bh, 29, main ? theme::primary : theme::surfaceHigh);
        font_.drawCentered(c, px + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, labels[size_t(i)], 22, main ? theme::onPrimary : theme::text,
                           main, bw - 20);
        if (requestButton_ == i) drawFocusRing(c, px, by, bw, bh, 29);
        hit(Rect{px, by, bw, bh}, [this, i] {
            requestButton_ = i;
            requestActivate();
        });
    }
}

void App::renderPackageRequest(Canvas& c) {
    renderScrim(c);
    bool decline = packageChoiceHasDecline();
    std::vector<const ls::TransferFile*> packages;
    uint64_t bytes = 0;
    for (const auto& f : incoming_.files) {
        if (!nsp::isPackageName(f.dto.fileName)) continue;
        packages.push_back(&f);
        bytes += f.dto.size;
    }
    // Up to two packages get their icon and details; more are listed by name.
    bool rich = packages.size() <= 2;
    size_t shown = rich ? packages.size() : std::min<size_t>(packages.size() > 4 ? 3 : packages.size(), 4);
    int rowH = rich ? 84 : 30;
    int headH = decline ? 214 : 188;
    int listH = int(shown) * rowH + (packages.size() > shown ? 30 : 0);
    int w = 700, h = headH + listH + 14 + 58 + 40 + 58 + 28;
    int x = (kScreenW - w) / 2, y = std::max(12, (kContentH - h) / 2 + 8), cx = x + w / 2;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);

    if (decline) {
        c.fillCircle(float(cx), float(y + 60), 34, theme::primaryContainer);
        drawIcon(c, deviceIcon(incoming_.sender.deviceType), float(cx), float(y + 60), 40, theme::onPrimaryContainer);
        font_.drawCentered(c, cx, y + 102, incoming_.sender.alias, 28, theme::text, true, w - 60);
        std::string sub = "#" + util::ipSuffix(incoming_.senderIp);
        if (!incoming_.sender.deviceModel.empty()) sub += "  \xC2\xB7  " + incoming_.sender.deviceModel;
        font_.drawCentered(c, cx, y + 140, sub, 18, theme::textDim);
        std::string what = packages.size() == 1
                               ? util::format(tr("wants to send you an app package (%s)"), util::formatSize(bytes).c_str())
                               : util::format(tr("wants to send you %zu app packages (%s)"), packages.size(), util::formatSize(bytes).c_str());
        font_.drawCentered(c, cx, y + 174, what, 21, theme::text, false, w - 60);
    } else {
        c.fillCircle(float(cx), float(y + 60), 34, theme::primaryContainer);
        drawIcon(c, Icon::Install, float(cx), float(y + 60), 38, theme::onPrimaryContainer);
        font_.drawCentered(c, cx, y + 102, packages.size() == 1 ? tr("Install the app package?") : tr("Install the app packages?"), 28,
                           theme::text, true, w - 60);
        std::string sub = packages.size() < incoming_.files.size() ? tr("The other files are saved as usual.")
                                                                   : util::format(tr("From %s"), incoming_.sender.alias.c_str());
        font_.drawCentered(c, cx, y + 142, sub, 19, theme::textDim, false, w - 60);
    }

    int rx = x + 40, rw = w - 80, ry = y + headH;
    for (size_t i = 0; i < shown; i++) {
        const ls::TransferFile& f = *packages[i];
        const PackagePreview* p = preview(f.dto.fileName);
        std::string size = util::formatSize(f.dto.size);
        if (!rich) {
            drawIcon(c, Icon::Install, float(rx + 14), float(ry + 14), 22, theme::textDim);
            std::string label = p && !p->info.title.empty() ? p->info.title : f.dto.fileName;
            if (p && !packageKind(p->info).empty()) label += "  \xC2\xB7  " + packageKind(p->info);
            font_.draw(c, rx + 40, ry, label, 19, theme::text, false, rw - 160);
            font_.drawRight(c, rx + rw, ry, size, 19, theme::textDim);
            ry += rowH;
            continue;
        }
        int is = 72;
        if (p && !p->icon.empty()) {
            c.drawImage(p->icon, rx, ry);
        } else {
            c.fillRoundRect(rx, ry, is, is, 16, theme::surfaceHigh);
            drawIcon(c, Icon::Install, float(rx + is / 2), float(ry + is / 2), 34, theme::textDim);
        }
        // Without a title the full file name stands in for it; with one, the file name still shows underneath.
        std::string title = p && !p->info.title.empty() ? p->info.title : f.dto.fileName;
        int tx = rx + is + 18, tw = rw - is - 18;
        int sw = font_.measure(size, 18);
        font_.draw(c, tx, ry, title, 22, theme::text, true, tw - sw - 16);
        font_.drawRight(c, rx + rw, ry + 3, size, 18, theme::textDim);
        std::string detail = p ? packageKind(p->info) : "";
        if (p && !p->info.installedVersion.empty()) {
            std::string have = util::format(tr("installed: %s"), p->info.installedVersion.c_str());
            detail = detail.empty() ? have : detail + "  \xC2\xB7  " + have;
        }
        if (p && p->lookingUp) detail = detail.empty() ? tr("Looking up details...") : detail + "  \xC2\xB7  " + tr("Looking up details...");
        if (detail.empty()) font_.draw(c, tx, ry + 30, tr("Details appear when it starts installing."), 18, theme::textFaint, false, tw);
        else font_.draw(c, tx, ry + 30, detail, 18, theme::textDim, false, tw);
        if (title != f.dto.fileName) font_.draw(c, tx, ry + 55, f.dto.fileName, 15, theme::textFaint, false, tw);
        ry += rowH;
    }
    if (packages.size() > shown) {
        font_.draw(c, rx + 40, ry, util::format(tr("and %zu more"), packages.size() - shown), 19, theme::textFaint);
        ry += 30;
    }

    int sy = ry + 14, sh = 58;
    c.fillRoundRect(rx, sy, rw, sh, 14, theme::surfaceHigh);
    if (requestOnStorage_) drawFocusRing(c, rx, sy, rw, sh, 14);
    int ty = sy + (sh - font_.lineHeight(20)) / 2;
    font_.draw(c, rx + 20, ty, tr("Install to"), 20, theme::textDim);
    int si = installStorage_ == nsp::Storage::SdCard ? 0 : 1;
    std::string where = si == 0 ? tr("SD card") : tr("System memory");
    std::string free = storageFreeKnown_[si] ? util::format(tr("%s free"), util::formatSize(storageFree_[si]).c_str()) : "";
    // Arrows on both sides of the value, which the D-pad changes.
    int right = rx + rw - 22;
    float ay = float(sy + sh / 2);
    float rightArrow[] = {float(right), ay, float(right - 9), ay - 8, float(right - 9), ay + 8};
    c.fillPolygon(rightArrow, 3, si == 1 ? theme::textFaint : theme::primary);
    int fx = right - 22;
    if (!free.empty()) {
        font_.drawRight(c, fx, ty + 2, free, 17, theme::textDim);
        fx -= font_.measure(free, 17) + 12;
    }
    font_.drawRight(c, fx, ty, where, 20, theme::text, true);
    int left = fx - font_.measure(where, 20, true) - 14;
    float leftArrow[] = {float(left - 9), ay, float(left), ay - 8, float(left), ay + 8};
    c.fillPolygon(leftArrow, 3, si == 0 ? theme::textFaint : theme::primary);
    hit(Rect{rx, sy, rw, sh}, [this] {
        requestOnStorage_ = true;
        installStorage_ = installStorage_ == nsp::Storage::SdCard ? nsp::Storage::System : nsp::Storage::SdCard;
    });
    font_.drawCentered(c, cx, sy + sh + 10, tr("Installing happens as it arrives, so the package file takes no space."), 17, theme::textFaint,
                       false, w - 60);

    std::vector<const char*> labels;
    if (decline) labels.push_back(tr("Decline"));
    labels.push_back(tr("Save file"));
    labels.push_back(tr("Install"));
    int count = int(labels.size()), bw = decline ? 196 : 230, bh = 58, gap = 14, by = y + h - bh - 28;
    int bx = cx - (count * bw + (count - 1) * gap) / 2;
    for (int i = 0; i < count; i++) {
        int px = bx + i * (bw + gap);
        bool main = i == count - 1;
        c.fillRoundRect(px, by, bw, bh, 29, main ? theme::primary : theme::surfaceHigh);
        font_.drawCentered(c, px + bw / 2, by + bh / 2 - font_.lineHeight(21) / 2, labels[size_t(i)], 21, main ? theme::onPrimary : theme::text,
                           main, bw - 20);
        if (!requestOnStorage_ && requestButton_ == i) drawFocusRing(c, px, by, bw, bh, 29);
        hit(Rect{px, by, bw, bh}, [this, i] {
            requestOnStorage_ = false;
            requestButton_ = i;
            requestActivate();
        });
    }
}

void App::renderDowngradeQuestion(Canvas& c) {
    renderScrim(c);
    int w = 680, h = 330, x = (kScreenW - w) / 2, y = (kContentH - h) / 2 + 8, x0 = x + 40, iw = w - 80;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);
    const PackagePreview* p = preview(stream_.streamName);
    int tw = iw;
    if (p && !p->icon.empty()) {
        c.drawImage(p->icon, x + w - 40 - p->icon.w, y + 28);
        tw -= p->icon.w + 20;
    }
    font_.draw(c, x0, y + 32, tr("A newer version is installed"), 30, theme::text, true, tw);
    std::string name = p && !p->info.title.empty() ? p->info.title : stream_.streamName;
    font_.draw(c, x0, y + 80, name, 21, theme::text, false, tw);
    std::string detail = util::format(tr("The console has v%u and this package is v%u. Replace it with the older version?"), stream_.installedVersion,
                                      stream_.packageVersion);
    int ly = y + 122;
    for (const auto& line : font_.wrap(detail, 19, iw)) {
        font_.draw(c, x0, ly, line, 19, theme::textDim);
        ly += font_.lineHeight(19);
    }
    int bw = 220, bh = 58, by = y + h - bh - 28, cx = x + w / 2;
    int cancelX = cx - bw - 12, anywayX = cx + 12;
    c.fillRoundRect(cancelX, by, bw, bh, 29, theme::surfaceHigh);
    font_.drawCentered(c, cancelX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Cancel"), 22, theme::text);
    c.fillRoundRect(anywayX, by, bw, bh, 29, theme::primary);
    font_.drawCentered(c, anywayX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Install anyway"), 22, theme::onPrimary, true, bw - 20);
    drawFocusRing(c, installButton_ == 0 ? cancelX : anywayX, by, bw, bh, 29);
    hit(Rect{cancelX, by, bw, bh}, [this] {
        if (nsp::Installer* installer = services_.packageInstaller()) installer->answer(false);
    });
    hit(Rect{anywayX, by, bw, bh}, [this] {
        if (nsp::Installer* installer = services_.packageInstaller()) installer->answer(true);
    });
}

void App::renderUpdatePrompt(Canvas& c) {
    const NroOffer& offer = nroOffers_.front();
    bool install = offer.kind == NroOffer::Kind::Install;
    renderScrim(c);
    int w = 640, h = 404, x = (kScreenW - w) / 2, y = (kContentH - h) / 2 + 8;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);
    int cx = x + w / 2;
    if (offer.kind == NroOffer::Kind::Self || offer.icon.empty()) renderLogo(c, cx, y + 76, 96);
    else c.drawImage(offer.icon, cx - offer.icon.w / 2, y + 76 - offer.icon.h / 2);

    const char* title = offer.info.title.c_str();
    std::string heading = util::format(install ? tr("Install %s?") : tr("Update %s?"), title);
    font_.drawCentered(c, cx, y + 140, heading, 30, theme::text, true, w - 60);
    std::string version = offer.info.version.empty() ? tr("an unknown version") : util::format(tr("version %s"), offer.info.version.c_str());
    std::string what = offer.sender.empty() ? util::format(tr("Downloaded %s from GitHub."), version.c_str())
                                            : util::format(tr("%s sent %s."), offer.sender.c_str(), version.c_str());
    font_.drawCentered(c, cx, y + 190, what, 21, theme::text, false, w - 60);

    std::string now;
    if (offer.kind == NroOffer::Kind::Self) {
        now = util::format(tr("You're running version %s."), APP_VERSION_STRING);
    } else if (install) {
        now = tr("It isn't installed yet.");
    } else {
        int cmp = nro::compareVersions(offer.info.version, offer.installedVersion);
        if (cmp == 0) now = tr("You already have this version.");
        else if (offer.installedVersion.empty()) now = tr("You have an unknown version installed.");
        else if (cmp < 0) now = util::format(tr("You have version %s installed. This one is older."), offer.installedVersion.c_str());
        else now = util::format(tr("You have version %s installed."), offer.installedVersion.c_str());
    }
    font_.drawCentered(c, cx, y + 222, now, 19, theme::textDim, false, w - 60);
    if (!offer.target.empty()) font_.drawCentered(c, cx, y + 252, offer.target, 17, theme::textDim, false, w - 60);

    int bw = 220, bh = 58, by = y + h - bh - 28;
    int laterX = cx - bw - 12, updateX = cx + 12;
    c.fillRoundRect(laterX, by, bw, bh, 29, theme::surfaceHigh);
    font_.drawCentered(c, laterX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Not now"), 22, theme::text);
    c.fillRoundRect(updateX, by, bw, bh, 29, theme::primary);
    font_.drawCentered(c, updateX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, install ? tr("Install") : tr("Update"), 22,
                       theme::onPrimary, true);
    drawFocusRing(c, updateButton_ == 0 ? laterX : updateX, by, bw, bh, 29);
    hit(Rect{laterX, by, bw, bh}, [this] { skipNroOffer(); });
    hit(Rect{updateX, by, bw, bh}, [this] { acceptNroOffer(); });
}

void App::renderPackagePrompt(Canvas& c) {
    const PackageOffer& offer = packageOffers_.front();
    renderScrim(c);
    int w = 680, h = 400, x = (kScreenW - w) / 2, y = (kContentH - h) / 2 + 8;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);
    int cx = x + w / 2;
    if (!offer.icon.empty()) {
        c.drawImage(offer.icon, cx - offer.icon.w / 2, y + 64 - offer.icon.h / 2);
    } else {
        c.fillCircle(float(cx), float(y + 64), 38, theme::primaryContainer);
        drawIcon(c, Icon::Install, float(cx), float(y + 64), 40, theme::onPrimaryContainer);
    }
    std::string heading = offer.info.title.empty() ? tr("Install this package?") : util::format(tr("Install %s?"), offer.info.title.c_str());
    font_.drawCentered(c, cx, y + 122, heading, 30, theme::text, true, w - 60);
    std::string kind = packageKind(offer);
    if (kind.empty()) kind = offer.inspected ? util::baseName(offer.path) : tr("Reading the package...");
    font_.drawCentered(c, cx, y + 166, kind, 21, theme::text, false, w - 60);
    std::string size = util::formatSize(offer.size);
    std::string from = offer.sender.empty() ? size : util::format(tr("From %s  \xC2\xB7  %s"), offer.sender.c_str(), size.c_str());
    font_.drawCentered(c, cx, y + 196, from, 19, theme::textDim, false, w - 60);
    font_.drawCentered(c, cx, y + 240, tr("Where should it be installed?"), 20, theme::text, false, w - 60);

    const char* labels[] = {tr("Not now"), tr("System memory"), tr("SD card")};
    int bw = 200, bh = 58, gap = 12, by = y + h - bh - 28;
    int bx = cx - (3 * bw + 2 * gap) / 2;
    for (int i = 0; i < 3; i++) {
        int px = bx + i * (bw + gap);
        bool main = i == 2;
        c.fillRoundRect(px, by, bw, bh, 29, main ? theme::primary : theme::surfaceHigh);
        font_.drawCentered(c, px + bw / 2, by + bh / 2 - font_.lineHeight(21) / 2, labels[i], 21, main ? theme::onPrimary : theme::text, main,
                           bw - 20);
        if (packageButton_ == i) drawFocusRing(c, px, by, bw, bh, 29);
        hit(Rect{px, by, bw, bh}, [this, i] {
            packageButton_ = i;
            acceptPackageOffer();
        });
    }
}

void App::renderPackageInstall(Canvas& c) {
    using State = nsp::InstallStatus::State;
    renderScrim(c);
    int w = 680, h = 360, x = (kScreenW - w) / 2, y = (kContentH - h) / 2 + 8;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);
    int x0 = x + 40, iw = w - 80;
    std::string name = packageTitle(installing_);
    std::string kind = packageKind(installing_);
    if (!kind.empty()) name += "  \xC2\xB7  " + kind;
    int tw = iw;  // text beside the icon
    if (!installing_.icon.empty()) {
        c.drawImage(installing_.icon, x + w - 40 - installing_.icon.w, y + 28);
        tw -= installing_.icon.w + 20;
    }

    if (install_.state == State::Running) {
        font_.draw(c, x0, y + 32, tr("Installing"), 30, theme::text, true, tw);
        font_.draw(c, x0, y + 80, name, 21, theme::text, false, tw);
        std::string step;
        switch (install_.step) {
            case nsp::InstallStatus::Step::Preparing: step = tr("Reading the package..."); break;
            case nsp::InstallStatus::Step::Copying: step = tr("Copying and checking the game data..."); break;
            case nsp::InstallStatus::Step::Registering: step = tr("Adding it to the HOME menu..."); break;
        }
        font_.draw(c, x0, y + 116, step, 19, theme::textDim, false, tw);
        float p = install_.total ? float(double(install_.done) / double(install_.total)) : 0.0f;
        drawProgressBar(c, x0, y + 160, iw, 14, std::min(p, 1.0f), theme::surfaceHigh, theme::primary);
        font_.draw(c, x0, y + 186,
                   util::format(tr("%s of %s"), util::formatSize(install_.done).c_str(), util::formatSize(install_.total).c_str()), 19,
                   theme::textDim);
        double secs = now_ > installStartedMs_ ? double(now_ - installStartedMs_) / 1000.0 : 0;
        if (secs > 1 && install_.done > 0) font_.drawRight(c, x0 + iw, y + 186, util::formatSpeed(double(install_.done) / secs), 19, theme::textDim);
        font_.drawCentered(c, x + w / 2, y + h - 64, tr("Keep the console on and the SD card in until it's done."), 18, theme::textFaint,
                           false, iw);
        return;
    }

    bool newer = install_.newerInstalled;
    font_.draw(c, x0, y + 32, newer ? tr("A newer version is installed") : tr("Install failed"), 30, newer ? theme::text : theme::danger, true,
               tw);
    font_.draw(c, x0, y + 80, name, 21, theme::text, false, tw);
    std::string detail = newer ? util::format(tr("The console has v%u and this package is v%u. Replace it with the older version?"),
                                              install_.installedVersion, install_.packageVersion)
                               : install_.error;
    int ly = y + 122;
    for (const auto& line : font_.wrap(detail, 19, tw)) {
        if (ly > y + h - 120) break;
        font_.draw(c, x0, ly, line, 19, theme::textDim);
        ly += font_.lineHeight(19);
    }

    int bw = 220, bh = 58, by = y + h - bh - 28, cx = x + w / 2;
    if (newer) {
        int cancelX = cx - bw - 12, anywayX = cx + 12;
        c.fillRoundRect(cancelX, by, bw, bh, 29, theme::surfaceHigh);
        font_.drawCentered(c, cancelX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Cancel"), 22, theme::text);
        c.fillRoundRect(anywayX, by, bw, bh, 29, theme::primary);
        font_.drawCentered(c, anywayX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Install anyway"), 22, theme::onPrimary, true,
                           bw - 20);
        drawFocusRing(c, installButton_ == 0 ? cancelX : anywayX, by, bw, bh, 29);
        hit(Rect{cancelX, by, bw, bh}, [this] { installOpen_ = false; });
        hit(Rect{anywayX, by, bw, bh}, [this] { startPackageInstall(true); });
    } else {
        int okX = cx - bw / 2;
        c.fillRoundRect(okX, by, bw, bh, 29, theme::primary);
        font_.drawCentered(c, cx, by + bh / 2 - font_.lineHeight(22) / 2, tr("OK"), 22, theme::onPrimary, true);
        drawFocusRing(c, okX, by, bw, bh, 29);
        hit(Rect{okX, by, bw, bh}, [this] { installOpen_ = false; });
    }
}

void App::renderProgress(Canvas& c, bool receiving) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;

    const std::vector<ls::TransferFile>& files = receiving ? incoming_.files : outgoing_.files;
    const ls::DeviceInfo& peer = receiving ? incoming_.sender : outgoing_.target.info;
    std::string peerIp = receiving ? incoming_.senderIp : outgoing_.target.ip;
    uint64_t started = receiving ? incoming_.startedMs : outgoing_.startedMs;
    uint64_t finished = receiving ? incoming_.finishedMs : outgoing_.finishedMs;
    std::string message = receiving ? incoming_.message : outgoing_.message;

    std::string title;
    Color messageColor = theme::textDim;
    bool active = false, waiting = false;
    bool allInstalled = receiving && !files.empty() &&
                        std::all_of(files.begin(), files.end(), [](const ls::TransferFile& f) { return f.install; });
    if (receiving) {
        switch (incoming_.state) {
            case ls::IncomingState::Receiving: title = allInstalled ? tr("Installing") : tr("Receiving files"); active = true; break;
            case ls::IncomingState::Finished:
                title = allInstalled ? tr("Installed") : tr("Files received");
                messageColor = theme::success;
                message = allInstalled ? tr("Find it on the HOME menu.") : util::format(tr("Saved to %s"), incoming_.saveDir.c_str());
                break;
            case ls::IncomingState::Canceled: title = tr("Transfer canceled"); messageColor = theme::danger; break;
            case ls::IncomingState::Failed: title = tr("Finished with errors"); messageColor = theme::danger; break;
            default: break;
        }
    } else {
        switch (outgoing_.state) {
            case ls::OutgoingState::Waiting: title = tr("Waiting for response"); waiting = true; active = true;
                message = util::format(tr("Waiting for %s to accept the request..."), peer.alias.c_str()); break;
            case ls::OutgoingState::NeedPin: title = tr("PIN required"); waiting = true; active = true;
                message = outgoing_.pinRejected ? tr("The PIN was wrong.") : tr("The receiver requires a PIN."); break;
            case ls::OutgoingState::Sending: title = tr("Sending files"); active = true; break;
            case ls::OutgoingState::Finished: title = tr("Sent"); messageColor = theme::success; break;
            case ls::OutgoingState::Declined: title = tr("Declined"); messageColor = theme::danger; break;
            case ls::OutgoingState::Busy: title = tr("Receiver busy"); messageColor = theme::danger; break;
            case ls::OutgoingState::Failed: title = tr("Transfer failed"); messageColor = theme::danger; break;
            case ls::OutgoingState::Canceled: title = tr("Transfer canceled"); messageColor = theme::danger; break;
            default: break;
        }
    }

    if (!receiving && multiTotal_ > 1) {
        title += util::format(tr("  \xC2\xB7  %d of %d"), multiTotal_ - int(multiQueue_.size()), multiTotal_);
    }
    font_.draw(c, x0, 26, title, 34, theme::text, true);
    c.fillCircle(float(x0 + 22), 110, 22, theme::primaryContainer);
    drawIcon(c, deviceIcon(peer.deviceType), float(x0 + 22), 110, 26, theme::onPrimaryContainer);
    font_.draw(c, x0 + 58, 96, util::format(receiving ? tr("From %s") : tr("To %s"), peer.alias.c_str()), 22, theme::text, true, w - 300);
    font_.drawRight(c, x0 + w, 98, peerIp, 19, theme::textFaint);

    ls::TransferTotals t = ls::totals(files);
    if (waiting) {
        drawSpinner(c, float(x0 + 22), 178, 18, 4, now_, theme::primary);
        font_.draw(c, x0 + 58, 166, message, 21, theme::textDim, false, w - 60);
    } else {
        float p = t.totalBytes ? float(double(t.doneBytes) / double(t.totalBytes)) : (active ? 0.0f : 1.0f);
        drawProgressBar(c, x0, 150, w, 14, p, theme::surfaceHigh, theme::primary);
        std::string left = util::format(tr("%s of %s  \xC2\xB7  %zu/%zu files"), util::formatSize(t.doneBytes).c_str(),
                                        util::formatSize(t.totalBytes).c_str(), t.finishedFiles, t.files);
        font_.draw(c, x0, 176, left, 19, theme::textDim);
        uint64_t end = active ? now_ : (finished ? finished : now_);
        double secs = started && end > started ? double(end - started) / 1000.0 : 0;
        if (secs > 0.2 && t.doneBytes > 0) {
            double speed = double(t.doneBytes) / secs;
            std::string right = util::formatSpeed(speed);
            if (active && speed > 1 && t.totalBytes > t.doneBytes) {
                right += "  \xC2\xB7  " + util::format(tr("%s left"), util::formatDuration(uint64_t(double(t.totalBytes - t.doneBytes) / speed)).c_str());
            } else if (!active) {
                right += "  \xC2\xB7  " + util::formatDuration(uint64_t(secs + 0.5));
            }
            font_.drawRight(c, x0 + w, 176, right, 19, theme::textDim);
        }
        if (!message.empty()) font_.draw(c, x0, 208, message, 20, messageColor, false, w);
    }

    int listY = 252, listH = kContentH - listY - 12, rowH = 62;
    progressList_.layout(int(files.size()), rowH, listH);
    scrollArea(Rect{x0, listY, w, listH}, progressList_);
    c.pushClip(Rect{kContentX, listY, kContentW, listH});
    for (size_t i = 0; i < files.size(); i++) {
        int y = listY + int(i) * rowH - progressList_.scroll;
        if (y + rowH < listY || y > listY + listH) continue;
        const auto& f = files[i];
        int h = rowH - 8;
        c.fillRoundRect(x0, y, w, h, 12, theme::surface);
        const PackagePreview* pv = receiving && f.install ? preview(f.dto.fileName) : nullptr;
        if (pv && !pv->smallIcon.empty()) {
            c.drawImage(pv->smallIcon, x0 + 32 - pv->smallIcon.w / 2, y + h / 2 - pv->smallIcon.h / 2);
        } else {
            drawIcon(c, f.install ? Icon::Install : fileIcon(f.dto.fileType), float(x0 + 32), float(y + h / 2), 28, theme::textDim);
        }
        std::string name = f.dto.fileName;
        if (!f.installTitle.empty()) name = f.installTitle;
        else if (pv && !pv->info.title.empty()) name = pv->info.title;
        if (pv && !packageKind(pv->info).empty()) name += "  \xC2\xB7  " + packageKind(pv->info);
        font_.draw(c, x0 + 60, y + 6, name, 20, theme::text, false, w - 300);
        font_.drawRight(c, x0 + w - 20, y + 6, util::formatSize(f.dto.size), 18, theme::textFaint);
        int sy = y + 34;
        switch (f.state) {
            case ls::FileState::Transferring: {
                if (f.install && f.transferred >= f.dto.size) {
                    font_.draw(c, x0 + 60, sy - 2, tr("Adding it to the HOME menu..."), 16, theme::textFaint, false, w - 90);
                    break;
                }
                float p = f.dto.size ? float(double(f.transferred) / double(f.dto.size)) : 0.0f;
                drawProgressBar(c, x0 + 60, sy + 5, w - 84, 6, p, theme::surfaceHigh, theme::primary);
                break;
            }
            case ls::FileState::Done: {
                drawIcon(c, Icon::Check, float(x0 + 70), float(sy + 8), 18, theme::success);
                std::string done = receiving && !f.path.empty() ? f.path : tr("Done");
                if (f.install) {
                    done = f.alreadyInstalled ? tr("Already installed")
                           : incoming_.installStorage == nsp::Storage::SdCard ? tr("Installed to the SD card")
                                                                              : tr("Installed to system memory");
                }
                font_.draw(c, x0 + 84, sy - 2, done, 16, theme::textFaint, false, w - 120);
                break;
            }
            case ls::FileState::Failed:
                font_.draw(c, x0 + 60, sy - 2, tr("Failed: ") + f.error, 16, theme::danger, false, w - 90);
                break;
            case ls::FileState::Skipped: font_.draw(c, x0 + 60, sy - 2, tr("Skipped"), 16, theme::textFaint); break;
            case ls::FileState::Queued:
                font_.draw(c, x0 + 60, sy - 2, f.install ? tr("Waiting to install") : tr("Waiting"), 16, theme::textFaint);
                break;
        }
    }
    c.popClip();
}

void App::renderMessage(Canvas& c) {
    renderScrim(c);
    const ls::ReceivedMessage& m = messages_.front();
    int w = 760, h = 500, x = (kScreenW - w) / 2, y = (kContentH - h) / 2 + 8;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);
    if (m.title.empty()) {
        drawIcon(c, Icon::Text, float(x + 52), float(y + 52), 34, theme::primary);
        font_.draw(c, x + 84, y + 28, tr("Message"), 28, theme::text, true);
        font_.draw(c, x + 84, y + 64, util::format(tr("from %s"), m.alias.c_str()), 19, theme::textDim, false, w - 120);
    } else {
        font_.draw(c, x + 40, y + 40, m.title, 28, theme::text, true, w - 80);
    }

    int tx = x + 40, ty = y + 112, tw = w - 80, th = h - 112 - 100;
    c.fillRoundRect(tx - 16, ty - 12, tw + 32, th + 24, 16, theme::bg);
    auto lines = font_.wrap(m.text, 22, tw);
    int lh = font_.lineHeight(22);
    messageScroll_.layout(int(lines.size()), lh, th);
    scrollArea(Rect{tx, ty, tw, th}, messageScroll_);
    c.pushClip(Rect{tx, ty, tw, th});
    for (size_t i = 0; i < lines.size(); i++) {
        int ly = ty + int(i) * lh - messageScroll_.scroll;
        if (ly + lh < ty || ly > ty + th) continue;
        font_.draw(c, tx, ly, lines[i], 22, theme::text);
    }
    c.popClip();

    int bw = 220, bh = 58, bx = x + w / 2 - bw / 2, by = y + h - bh - 22;
    c.fillRoundRect(bx, by, bw, bh, 29, theme::primary);
    font_.drawCentered(c, bx + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Close"), 22, theme::onPrimary, true);
    drawFocusRing(c, bx, by, bw, bh, 29);
    hit(Rect{bx, by, bw, bh}, [this] {
        if (!messages_.empty()) messages_.pop_front();
        messageScroll_ = ListView();
    });
}

void App::renderBrowser(Canvas& c) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;

    bool folderMode = browserMode_ != BrowserMode::Files;
    bool picking = browserMode_ == BrowserMode::SaveFolder;
    if (picking) {
        font_.draw(c, x0, 22, tr("Save received files to"), 32, theme::text, true);
        std::string now = tr("Now: ") + settings_.saveDir;
        int nowW = std::min(font_.measure(now, 18), w - 420);
        font_.draw(c, x0 + w - nowW, 30, now, 18, theme::textFaint, false, nowW);
    } else {
        font_.draw(c, x0, 22, folderMode ? tr("Choose folders") : tr("Choose files"), 32, theme::text, true);
        uint64_t total = 0;
        for (const auto& s : selection_) total += s.size;
        std::string summary = selection_.empty() ? tr("Nothing selected") : util::format(tr("%zu selected"), selection_.size());
        if (total > 0) summary += "  \xC2\xB7  " + util::formatSize(total);
        font_.drawRight(c, x0 + w, 30, summary, 20, selection_.empty() ? theme::textFaint : theme::primary);
    }

    // Path with a back button.
    c.fillRoundRect(x0, 70, 44, 36, 12, theme::surface);
    drawIcon(c, Icon::Up, float(x0 + 22), 88, 22, theme::textDim);
    hit(Rect{x0, 70, 44, 36}, [this] { browserBack(); });
    font_.draw(c, x0 + 58, 88 - font_.lineHeight(19) / 2, browserPath_, 19, theme::textDim, false, w - 60);

    int listY = 122, listH = kContentH - listY - 10, rowH = 60;
    browserList_.layout(int(entries_.size()), rowH, listH);
    if (!browserError_.empty() || entries_.empty()) {
        std::string empty = picking      ? tr("This folder is empty. Press X to save here.")
                            : folderMode ? tr("This folder is empty. Press X to choose it.")
                                         : tr("This folder is empty");
        font_.drawCentered(c, x0 + w / 2, listY + 80, browserError_.empty() ? empty : browserError_, 22, theme::textDim);
        return;
    }
    scrollArea(Rect{x0, listY, w, listH}, browserList_);
    c.pushClip(Rect{kContentX, listY, kContentW, listH});
    for (size_t i = 0; i < entries_.size(); i++) {
        int y = listY + int(i) * rowH - browserList_.scroll;
        if (y + rowH < listY || y > listY + listH) continue;
        const auto& e = entries_[i];
        bool focused = browserList_.focus == int(i);
        bool selected = !picking && isSelected(e.path);
        int h = rowH - 6;
        if (focused) c.fillRoundRect(x0, y, w, h, 12, theme::surfaceHigh);
        else if (selected) c.fillRoundRect(x0, y, w, h, 12, theme::surface);
        // Folder modes still list files for context, but they cannot be picked.
        bool disabled = folderMode && !e.dir;
        if (e.dir) drawIcon(c, Icon::Folder, float(x0 + 30), float(y + h / 2), 32, theme::primary);
        else if (disabled) drawIcon(c, fileIcon(util::mimeType(e.name)), float(x0 + 30), float(y + h / 2), 30, theme::textFaint);
        else drawFileThumb(c, e.path, fileIcon(util::mimeType(e.name)), x0 + 30, y + h / 2, theme::textDim);
        font_.draw(c, x0 + 62, y + h / 2 - font_.lineHeight(21) / 2, e.name, 21, disabled ? theme::textFaint : theme::text, false, w - 300);
        int index = int(i);
        if (disabled) {
            font_.drawRight(c, x0 + w - 64, y + h / 2 - font_.lineHeight(18) / 2, util::formatSize(e.size), 18, theme::textFaint);
            continue;
        }
        if (picking) {
            hit(Rect{x0, std::max(y, listY), w, h}, [this, index] {
                browserList_.focus = index;
                browserActivate();
            });
            continue;
        }
        font_.drawRight(c, x0 + w - 64, y + h / 2 - font_.lineHeight(18) / 2, e.dir ? tr("Folder") : util::formatSize(e.size), 18, theme::textFaint);
        if (!e.dir || selected || folderMode) drawCheckCircle(c, float(x0 + w - 30), float(y + h / 2), 13, selected);
        // Tapping the check mark selects; tapping elsewhere opens folders or selects files.
        hit(Rect{x0, std::max(y, listY), w - 64, h}, [this, index] {
            browserList_.focus = index;
            browserActivate();
        });
        BrowserEntry entry = e;
        hit(Rect{x0 + w - 64, std::max(y, listY), 64, h}, [this, entry, index] {
            browserList_.focus = index;
            browserToggle(entry);
        });
    }
    c.popClip();
}

void App::drawFileThumb(Canvas& c, const std::string& path, Icon icon, int cx, int cy, Color color) {
    std::string ext = util::toLower(util::extension(path));
    if (!path.empty() && (ext == "jpg" || ext == "jpeg" || ext == "png")) {
        if (!iconThumbs_) iconThumbs_ = std::make_unique<ThumbnailCache>(44, 44, 48);
        if (const Image* img = iconThumbs_->get(path)) {
            c.drawImage(*img, cx - img->w / 2, cy - img->h / 2);
            return;
        }
    }
    drawIcon(c, icon, float(cx), float(cy), 30, color);
}

void App::renderEditor(Canvas& c) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;
    font_.draw(c, x0, 22, tr("Selection"), 32, theme::text, true);
    if (selection_.empty()) {
        font_.drawCentered(c, x0 + w / 2, 200, tr("Nothing selected"), 22, theme::textDim);
        return;
    }
    int listY = 84, listH = kContentH - listY - 10, rowH = 64;
    editorList_.layout(int(selection_.size()), rowH, listH);
    scrollArea(Rect{x0, listY, w, listH}, editorList_);
    c.pushClip(Rect{kContentX, listY, kContentW, listH});
    for (size_t i = 0; i < selection_.size(); i++) {
        int y = listY + int(i) * rowH - editorList_.scroll;
        if (y + rowH < listY || y > listY + listH) continue;
        const auto& s = selection_[i];
        bool focused = editorList_.focus == int(i);
        int h = rowH - 8;
        c.fillRoundRect(x0, y, w, h, 12, focused ? theme::surfaceHigh : theme::surface);
        if (focused) drawFocusRing(c, x0, y, w, h, 12);
        Icon icon = s.item.isText ? Icon::Text : (s.dir ? Icon::Folder : fileIcon(util::mimeType(s.label)));
        if (s.item.isText || s.dir) drawIcon(c, icon, float(x0 + 32), float(y + h / 2), 30, s.dir ? theme::primary : theme::textDim);
        else drawFileThumb(c, s.item.path, icon, x0 + 32, y + h / 2, theme::textDim);
        font_.draw(c, x0 + 64, y + h / 2 - font_.lineHeight(21) / 2, s.label, 21, theme::text, false, w - 260);
        std::string size = s.dir ? tr("Folder") : util::formatSize(s.size);
        font_.drawRight(c, x0 + w - 70, y + h / 2 - font_.lineHeight(18) / 2, size, 18, theme::textFaint);
        drawIcon(c, Icon::Close, float(x0 + w - 32), float(y + h / 2), 26, theme::textDim);
        size_t index = i;
        hit(Rect{x0 + w - 60, std::max(y, listY), 60, h}, [this, index] { removeSelection(index); });
        hit(Rect{x0, std::max(y, listY), w - 60, h}, [this, index] { editorList_.focus = int(index); });
    }
    c.popClip();
}

void App::renderHintBar(Canvas& c, const std::vector<Hint>& hints) {
    int y = kContentH;
    c.fillRect(0, y, kScreenW, kHintH, theme::hintBar);
    c.fillRect(0, y, kScreenW, 1, theme::outline);
    int cy = y + kHintH / 2;
    int x = kScreenW - 32;
    for (auto it = hints.rbegin(); it != hints.rend(); ++it) {
        // Unlabeled hints bind a button whose action is already shown on screen.
        if (it->label.empty()) continue;
        int lw = font_.measure(it->label, 20);
        int gw = buttonGlyphWidth(it->button, 28);
        int total = gw + 10 + lw;
        int left = x - total;
        drawButtonGlyph(c, font_, left + gw / 2, cy, it->button, 28);
        font_.draw(c, left + gw + 10, cy - font_.lineHeight(20) / 2, it->label, 20, theme::text);
        hit(Rect{left - 8, y, total + 16, kHintH}, it->action);
        x = left - 30;
    }
}

void App::renderToast(Canvas& c) {
    if (toast_.empty() || now_ >= toastUntil_) return;
    int w = std::min(font_.measure(toast_, 20) + 48, kScreenW - 120);
    int h = 50, x = (kScreenW - w) / 2, y = kContentH - h - 20;
    c.fillRoundRect(x, y, w, h, 25, theme::surfaceHigh);
    c.strokeRoundRect(x, y, w, h, 25, 1, theme::outline);
    font_.drawCentered(c, kScreenW / 2, y + h / 2 - font_.lineHeight(20) / 2, toast_, 20, theme::text, false, w - 40);
}

} // namespace ui
