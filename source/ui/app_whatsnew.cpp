#include <algorithm>

#include "app.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

namespace {

// Versions are dotted numbers; anything else ("dev") never counts as an update.
bool isRelease(const std::string& v) {
    return nro::compareVersions(v, v) == 0;
}

Icon noteIcon(const std::string& name) {
    if (name == "install") return Icon::Install;
    if (name == "web") return Icon::Web;
    if (name == "lock") return Icon::Lock;
    if (name == "send") return Icon::Send;
    if (name == "receive") return Icon::Receive;
    if (name == "settings") return Icon::Settings;
    if (name == "history") return Icon::History;
    if (name == "image") return Icon::Image;
    return Icon::Check;
}

// Text in the current language, or English.
std::string localized(const json::Value& texts) {
    if (texts.isString()) return texts.asString("");
    std::string text = texts[currentLanguage()].asString("");
    return text.empty() ? texts["en"].asString("") : text;
}

} // namespace

void App::loadWhatsNew(const std::string& dir) {
    std::string text;
    json::Value v;
    if (util::readFile(util::joinPath(dir, "whatsnew.json"), text) && json::parse(text, v) && v.isObject()) notes_ = v;

    ls::Settings s = core_.settings();
    if (s.lastVersion == version_ || !isRelease(version_)) return;
    // A first run has nothing to compare with. Settings without a last version are from before this dialog existed.
    bool updated = !core_.firstRun() && (s.lastVersion.empty() || nro::compareVersions(s.lastVersion, version_) < 0);
    if (updated) openWhatsNew(s.lastVersion.empty() ? "?" : s.lastVersion);
    if (!whatsNewOpen_) {
        s.lastVersion = version_;
        core_.applySettings(s);
    }
}

void App::openWhatsNew(const std::string& fromVersion) {
    // The notes of every version since the last one that ran, or of this version only.
    notesShown_.clear();
    bool since = !fromVersion.empty() && isRelease(fromVersion);
    for (const auto& kv : notes_.members()) {
        const std::string& v = kv.first;
        if (!isRelease(v) || nro::compareVersions(v, version_) > 0) continue;
        if (since ? nro::compareVersions(v, fromVersion) > 0 : v == version_) notesShown_.push_back(v);
    }
    std::sort(notesShown_.begin(), notesShown_.end(),
              [](const std::string& a, const std::string& b) { return nro::compareVersions(a, b) > 0; });
    if (notesShown_.empty()) {
        if (fromVersion.empty()) toast(util::format(tr("You're running version %s."), version_.c_str()));
        return;
    }
    notesFrom_ = fromVersion == "?" ? "" : fromVersion;
    whatsNewOpen_ = true;
    whatsNewScroll_ = ListView();
}

void App::closeWhatsNew() {
    whatsNewOpen_ = false;
    ls::Settings s = core_.settings();
    if (s.lastVersion != version_ && isRelease(version_)) {
        s.lastVersion = version_;
        core_.applySettings(s);
    }
}

void App::renderWhatsNew(Canvas& c) {
    renderScrim(c);
    struct Item {
        Icon icon;
        std::string title;
        std::vector<std::string> lines;
    };
    struct Section {
        std::string version;
        std::vector<Item> items;
    };
    int w = 760, x0pad = 44, iconSize = 46, gap = 20;
    int textW = w - 2 * x0pad - iconSize - gap;
    int titleH = font_.lineHeight(21), lineH = font_.lineHeight(17), itemGap = 20;
    std::vector<Section> sections;
    int contentH = 0;
    for (const auto& v : notesShown_) {
        Section sec{v, {}};
        for (const auto& n : notes_[v].elements()) {
            Item it{noteIcon(n["icon"].asString("")), localized(n["title"]), font_.wrap(localized(n["text"]), 17, textW)};
            contentH += std::max(iconSize, titleH + 4 + int(it.lines.size()) * lineH) + itemGap;
            sec.items.push_back(std::move(it));
        }
        if (notesShown_.size() > 1) contentH += font_.lineHeight(18) + 10;
        sections.push_back(std::move(sec));
    }
    contentH = std::max(0, contentH - itemGap);

    int headH = 118, footH = 100, maxListH = kContentH - 48 - headH - footH;
    int listH = std::min(contentH, maxListH);
    int h = headH + listH + footH;
    int x = (kScreenW - w) / 2, y = (kContentH - h) / 2 + 4;
    c.fillRoundRect(x, y, w, h, 28, theme::surface);

    renderLogo(c, x + x0pad + 34, y + 36 + 34, 68);
    int hx = x + x0pad + 68 + 20;
    std::string title = util::format(tr("What's new in %s"), version_.c_str());
    if (notesFrom_.empty()) {
        font_.draw(c, hx, y + 70 - font_.lineHeight(30) / 2, title, 30, theme::text, true, w - (hx - x) - x0pad);
    } else {
        font_.draw(c, hx, y + 40, title, 30, theme::text, true, w - (hx - x) - x0pad);
        font_.draw(c, hx, y + 80, util::format(tr("Updated from %s"), notesFrom_.c_str()), 18, theme::textDim);
    }

    int lx = x + x0pad, ly = y + headH;
    whatsNewScroll_.layout(contentH, 1, listH);
    scrollArea(Rect{x, ly, w, listH}, whatsNewScroll_);
    c.pushClip(Rect{x, ly, w, listH});
    int cy = ly - whatsNewScroll_.scroll;
    for (const auto& sec : sections) {
        if (sections.size() > 1) {
            font_.draw(c, lx, cy, util::format(tr("Version %s"), sec.version.c_str()), 18, theme::textFaint, true);
            cy += font_.lineHeight(18) + 10;
        }
        for (const auto& it : sec.items) {
            int itemH = std::max(iconSize, titleH + 4 + int(it.lines.size()) * lineH);
            if (cy + itemH >= ly && cy <= ly + listH) {
                c.fillRoundRect(lx, cy, iconSize, iconSize, 12, theme::surfaceHigh);
                drawIcon(c, it.icon, float(lx + iconSize / 2), float(cy + iconSize / 2), 24, theme::primary);
                int tx = lx + iconSize + gap;
                font_.draw(c, tx, cy, it.title, 21, theme::text, true, textW);
                int ty = cy + titleH + 4;
                for (const auto& line : it.lines) {
                    font_.draw(c, tx, ty, line, 17, theme::textDim);
                    ty += lineH;
                }
            }
            cy += itemH + itemGap;
        }
    }
    c.popClip();
    if (contentH > listH) {
        // A thin bar shows there's more to scroll to.
        int track = listH - 8, thumb = std::max(30, track * listH / contentH);
        int at = whatsNewScroll_.maxScroll() ? (track - thumb) * whatsNewScroll_.scroll / whatsNewScroll_.maxScroll() : 0;
        c.fillRoundRect(x + w - 16, ly + 4 + at, 5, thumb, 2, theme::outline);
    }

    int bw = 220, bh = 58, bx = x + w - x0pad - bw, by = y + h - bh - 26;
    font_.draw(c, lx, by + bh / 2 - font_.lineHeight(16) / 2, tr("Full release notes: github.com/azselim/localsend-nx"), 16,
               theme::textFaint, false, bx - lx - 20);
    c.fillRoundRect(bx, by, bw, bh, 29, theme::primary);
    font_.drawCentered(c, bx + bw / 2, by + bh / 2 - font_.lineHeight(22) / 2, tr("Got it"), 22, theme::onPrimary, true);
    drawFocusRing(c, bx, by, bw, bh, 29);
    hit(Rect{bx, by, bw, bh}, [this] { closeWhatsNew(); });
}

} // namespace ui
