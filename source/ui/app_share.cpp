#include "app.hpp"
#include "qr.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

void App::shareSelection() {
    if (selection_.empty()) {
        toast(tr("Choose files or text to share first"));
        return;
    }
    std::vector<ls::SendItem> items;
    for (const auto& s : selection_) items.push_back(s.item);
    std::string error;
    if (!core_.startShare(items, &error)) toast(error);
    else visitorButton_ = 1;
}

const ls::ShareVisitor* App::pendingVisitor() const {
    for (const auto& v : share_.visitors) {
        if (v.state == ls::VisitorState::Pending) return &v;
    }
    return nullptr;
}

void App::drawQr(Canvas& c, const std::string& text, int x, int y, int maxSize) {
    if (text != qrText_) {
        qrText_ = text;
        qrModules_ = qrEncode(text, qrSize_);
    }
    if (qrModules_.empty()) return;
    // Light quiet zone of two modules around the code.
    int total = qrSize_ + 4;
    int scale = std::max(1, maxSize / total);
    int side = total * scale;
    c.fillRoundRect(x, y, side, side, float(scale * 2), rgb(0xFFFFFF));
    for (int r = 0; r < qrSize_; r++) {
        for (int col = 0; col < qrSize_; col++) {
            if (qrModules_[size_t(r * qrSize_ + col)]) c.fillRect(x + (col + 2) * scale, y + (r + 2) * scale, scale, scale, rgb(0x000000));
        }
    }
}

void App::renderWebPanel(Canvas& c, const std::string& title, const std::string& body, int& yOut) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;
    font_.draw(c, x0, 22, title, 32, theme::text, true);
    std::string url = core_.webAddress();
    int qy = 92, qs = 264;
    if (url.empty()) {
        font_.draw(c, x0, qy, tr("Connect to Wi-Fi first."), 22, theme::danger);
        yOut = qy + 60;
        return;
    }
    drawQr(c, core_.webLink(), x0, qy, qs);
    int tx = x0 + qs + 36, tw = w - qs - 36;
    int ty = qy + 4;
    for (const auto& line : font_.wrap(body, 20, tw)) {
        font_.draw(c, tx, ty, line, 20, theme::textDim);
        ty += font_.lineHeight(20);
    }
    ty += 14;
    font_.draw(c, tx, ty, url, 32, theme::primary, true, tw);
    yOut = qy + qs + 26;
    if (settings_.encryption) {
        font_.draw(c, tx, ty + 50, tr("Browsers will warn about the certificate; that's expected for local devices."), 17,
                   theme::textFaint, false, tw);
    }
}

void App::renderShare(Canvas& c) {
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin, y = 0;
    renderWebPanel(c, tr("Share via link"),
                   tr("Open this address in a browser on a phone or computer on the same Wi-Fi, or scan the code. "
                   "You choose who can download; a browser that scans the code is trusted and can download right away."),
                   y);
    std::string what = util::format(share_.fileCount == 1 ? tr("%zu file  \xC2\xB7  %s") : tr("%zu files  \xC2\xB7  %s"), share_.fileCount,
                                    util::formatSize(share_.totalBytes).c_str());
    font_.draw(c, x0, y, util::format(tr("Sharing %s"), what.c_str()), 22, theme::text, true);
    y += 44;
    if (share_.visitors.empty()) {
        font_.draw(c, x0, y, tr("Nobody has opened the link yet."), 20, theme::textFaint);
    }
    for (const auto& v : share_.visitors) {
        if (y > kContentH - 50) break;
        c.fillRoundRect(x0, y, w, 46, 12, theme::surface);
        drawIcon(c, Icon::Web, float(x0 + 26), float(y + 23), 26, theme::primary);
        font_.draw(c, x0 + 52, y + 23 - font_.lineHeight(20) / 2, v.ip, 20, theme::text);
        std::string status = v.state == ls::VisitorState::Pending ? tr("Waiting for you")
                           : v.state == ls::VisitorState::Denied  ? tr("Not allowed")
                                                                  : util::format(v.downloads == 1 ? tr("Allowed  \xC2\xB7  %d download") : tr("Allowed  \xC2\xB7  %d downloads"), v.downloads);
        font_.drawRight(c, x0 + w - 20, y + 23 - font_.lineHeight(18) / 2, status, 18,
                        v.state == ls::VisitorState::Denied ? theme::danger : theme::textDim);
        y += 54;
    }

    const ls::ShareVisitor* pending = pendingVisitor();
    if (!pending) return;
    std::string ip = pending->ip;
    renderScrim(c);
    int dw = 600, dh = 300, dx = (kScreenW - dw) / 2, dy = (kContentH - dh) / 2;
    c.fillRoundRect(dx, dy, dw, dh, 28, theme::surface);
    int cx = dx + dw / 2;
    c.fillCircle(float(cx), float(dy + 62), 34, theme::primaryContainer);
    drawIcon(c, Icon::Web, float(cx), float(dy + 62), 40, theme::onPrimaryContainer);
    font_.drawCentered(c, cx, dy + 110, util::format(tr("Allow %s?"), ip.c_str()), 28, theme::text, true, dw - 60);
    font_.drawCentered(c, cx, dy + 152, tr("A browser wants to see and download the shared files."), 19, theme::textDim, false, dw - 60);
    int bw = 200, bh = 56, by = dy + dh - bh - 26;
    int denyX = cx - bw - 12, allowX = cx + 12;
    c.fillRoundRect(denyX, by, bw, bh, 28, theme::surfaceHigh);
    font_.drawCentered(c, denyX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Deny"), 22, theme::text);
    c.fillRoundRect(allowX, by, bw, bh, 28, theme::primary);
    font_.drawCentered(c, allowX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Allow"), 22, theme::onPrimary, true);
    drawFocusRing(c, visitorButton_ == 0 ? denyX : allowX, by, bw, bh, 28);
    hit(Rect{denyX, by, bw, bh}, [this, ip] { core_.decideVisitor(ip, false); });
    hit(Rect{allowX, by, bw, bh}, [this, ip] { core_.decideVisitor(ip, true); });
}

void App::renderWebReceive(Canvas& c) {
    int x0 = kContentX + kMargin, y = 0;
    renderWebPanel(c, tr("Receive from a browser"),
                   tr("Open this address in a browser on a phone or computer on the same Wi-Fi, or scan the code, "
                   "then choose files. A browser that scans the code is trusted, so what it sends arrives without asking."),
                   y);
    font_.draw(c, x0, y, tr("Works with any browser, no app needed."), 20, theme::textFaint);
}

void App::shareHints(std::vector<Hint>& h) {
    if (const ls::ShareVisitor* v = pendingVisitor()) {
        std::string ip = v->ip;
        h.push_back({'A', visitorButton_ == 0 ? tr("Deny") : tr("Allow"), [this, ip] { core_.decideVisitor(ip, visitorButton_ != 0); }});
        h.push_back({'B', tr("Deny"), [this, ip] { core_.decideVisitor(ip, false); }});
        return;
    }
    h.push_back({'B', tr("Stop sharing"), [this] { core_.stopShare(); }});
}

} // namespace ui
