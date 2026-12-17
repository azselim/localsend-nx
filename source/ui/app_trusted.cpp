#include <ctime>

#include "app.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

static std::string formatDay(int64_t t) {
    const char* months[] = {tr("Jan"), tr("Feb"), tr("Mar"), tr("Apr"), tr("May"), tr("Jun"), tr("Jul"), tr("Aug"), tr("Sep"), tr("Oct"), tr("Nov"), tr("Dec")};
    time_t tt = time_t(t);
    tm when = *localtime(&tt);
    time_t now = time(nullptr);
    tm today = *localtime(&now);
    std::string date = util::format("%s %d", months[when.tm_mon], when.tm_mday);
    if (when.tm_year != today.tm_year) date += util::format(", %d", when.tm_year + 1900);
    return date;
}

static std::string formatLastSent(int64_t t) {
    if (t <= 0) return tr("Never sent");
    time_t tt = time_t(t), now = time(nullptr);
    tm when = *localtime(&tt), today = *localtime(&now);
    if (when.tm_year == today.tm_year && when.tm_yday == today.tm_yday) return tr("Last sent today");
    int days = int((now - tt) / 86400);
    if (days <= 1) return tr("Last sent yesterday");
    if (days < 30) return util::format(tr("Last sent %d days ago"), days);
    return util::format(tr("Last sent %s"), formatDay(t).c_str());
}

static bool phoneBrowser(const std::string& name) {
    return util::endsWith(name, "iPhone") || util::endsWith(name, "iPad") || util::endsWith(name, "Android");
}

void App::openTrustedBrowsers() {
    trustedOpen_ = true;
    trustedList_ = ListView();
    trustedConfirm_ = -1;
}

void App::trustedActivate() {
    int n = int(settings_.trustedBrowsers.size());
    if (n == 0 || trustedList_.focus > n) return;
    trustedConfirm_ = trustedList_.focus;
    trustedButton_ = 1;
}

void App::forgetTrusted() {
    ls::Settings s = core_.settings();
    int row = trustedConfirm_;
    trustedConfirm_ = -1;
    size_t n = s.trustedBrowsers.size();
    if (row < 0 || n == 0) return;
    if (row >= int(n)) {
        s.trustedBrowsers.clear();
        core_.applySettings(s);
        toast(util::format(n == 1 ? tr("Forgot %zu browser. It will be asked about again.") : tr("Forgot %zu browsers. They will be asked about again."), n));
        return;
    }
    // Matched by hash, in case the list changed while the dialog was open.
    std::string hash = settings_.trustedBrowsers.size() > size_t(row) ? settings_.trustedBrowsers[size_t(row)].hash : "";
    for (auto it = s.trustedBrowsers.begin(); it != s.trustedBrowsers.end(); ++it) {
        if (it->hash != hash) continue;
        std::string name = it->name;
        s.trustedBrowsers.erase(it);
        core_.applySettings(s);
        toast(util::format(tr("Forgot %s. It will be asked about again."), name.c_str()));
        break;
    }
}

void App::trustedHints(std::vector<Hint>& h) {
    if (trustedConfirm_ >= 0) {
        h.push_back({'A', trustedButton_ == 1 ? tr("Forget") : tr("Cancel"), [this] {
                         if (trustedButton_ == 1) forgetTrusted();
                         else trustedConfirm_ = -1;
                     }});
        h.push_back({'B', tr("Cancel"), [this] { trustedConfirm_ = -1; }});
        return;
    }
    if (!settings_.trustedBrowsers.empty()) h.push_back({'A', tr("Forget"), [this] { trustedActivate(); }});
    h.push_back({'B', tr("Back"), [this] { trustedOpen_ = false; }});
}

void App::renderTrustedBrowsers(Canvas& c) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;
    const auto& list = settings_.trustedBrowsers;
    int n = int(list.size());
    font_.draw(c, x0, 22, tr("Trusted browsers"), 32, theme::text, true);
    int ty = 74;
    for (const auto& line : font_.wrap(tr("These browsers send files without asking. Scan the code in \"Receive from a browser\" to add one."), 19, w)) {
        font_.draw(c, x0, ty, line, 19, theme::textDim);
        ty += font_.lineHeight(19);
    }
    if (n == 0) {
        font_.drawCentered(c, x0 + w / 2, 240, tr("No browsers are trusted"), 22, theme::textDim);
        return;
    }

    int listY = ty + 18, listH = kContentH - listY - 10, rowH = 76;
    trustedList_.layout(n + 1, rowH, listH);
    scrollArea(Rect{x0, listY, w, listH}, trustedList_);
    c.pushClip(Rect{kContentX, listY - 6, kContentW, listH + 12});
    for (int i = 0; i <= n; i++) {
        int y = listY + i * rowH - trustedList_.scroll;
        if (y + rowH < listY - 6 || y > listY + listH) continue;
        bool focused = trustedList_.focus == i && trustedConfirm_ < 0;
        int h = rowH - 10;
        c.fillRoundRect(x0, y, w, h, 14, focused ? theme::surfaceHigh : theme::surface);
        if (focused) drawFocusRing(c, x0, y, w, h, 14);
        if (i == n) {
            drawIcon(c, Icon::Close, float(x0 + 36), float(y + h / 2), 26, theme::danger);
            font_.draw(c, x0 + 72, y + h / 2 - font_.lineHeight(21) / 2, tr("Forget all browsers"), 21, theme::danger, true);
        } else {
            const ls::TrustedBrowser& b = list[size_t(i)];
            drawIcon(c, phoneBrowser(b.name) ? Icon::Mobile : Icon::Desktop, float(x0 + 36), float(y + h / 2), 30, theme::primary);
            font_.draw(c, x0 + 72, y + 9, b.name, 21, theme::text, true, w - 360);
            font_.draw(c, x0 + 72, y + 37, util::format(tr("Added %s"), formatDay(b.added).c_str()), 17, theme::textFaint, false, w - 360);
            font_.drawRight(c, x0 + w - 20, y + h / 2 - font_.lineHeight(18) / 2, formatLastSent(b.lastUsed), 18, theme::textDim);
        }
        hit(Rect{x0, std::max(y, listY), w, h}, [this, i] {
            trustedList_.focus = i;
            trustedActivate();
        });
    }
    c.popClip();

    if (trustedConfirm_ < 0) return;
    bool all = trustedConfirm_ >= n;
    renderScrim(c);
    int dw = 620, dh = 264, dx = (kScreenW - dw) / 2, dy = (kContentH - dh) / 2 + 8, iw = dw - 80;
    c.fillRoundRect(dx, dy, dw, dh, 28, theme::surface);
    std::string title = all ? tr("Forget all browsers?") : util::format(tr("Forget %s?"), list[size_t(trustedConfirm_)].name.c_str());
    font_.drawCentered(c, dx + dw / 2, dy + 34, title, 28, theme::text, true, iw);
    std::string detail = all ? tr("Each will be asked about again next time it sends files.")
                             : tr("It will be asked about again next time it sends files. Scan the code again to trust it.");
    int ly = dy + 88;
    for (const auto& line : font_.wrap(detail, 19, iw)) {
        font_.drawCentered(c, dx + dw / 2, ly, line, 19, theme::textDim);
        ly += font_.lineHeight(19);
    }
    int bw = 240, bh = 58, by = dy + dh - bh - 30, cx = dx + dw / 2;
    int cancelX = cx - bw - 12, forgetX = cx + 12;
    c.fillRoundRect(cancelX, by, bw, bh, 29, theme::surfaceHigh);
    font_.drawCentered(c, cancelX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Cancel"), 22, theme::text);
    c.fillRoundRect(forgetX, by, bw, bh, 29, theme::danger);
    font_.drawCentered(c, forgetX + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Forget"), 22, rgb(0x2A0B08), true, bw - 20);
    drawFocusRing(c, trustedButton_ == 0 ? cancelX : forgetX, by, bw, bh, 29);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    hit(Rect{cancelX, by, bw, bh}, [this] { trustedConfirm_ = -1; });
    hit(Rect{forgetX, by, bw, bh}, [this] { forgetTrusted(); });
}

} // namespace ui
