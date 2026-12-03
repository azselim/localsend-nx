#include <ctime>

#include "app.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

static std::string formatWhen(int64_t t) {
    const char* months[] = {tr("Jan"), tr("Feb"), tr("Mar"), tr("Apr"), tr("May"), tr("Jun"), tr("Jul"), tr("Aug"), tr("Sep"), tr("Oct"), tr("Nov"), tr("Dec")};
    time_t tt = time_t(t);
    tm when = *localtime(&tt);
    time_t now = time(nullptr);
    tm today = *localtime(&now);
    std::string clock = util::format("%02d:%02d", when.tm_hour, when.tm_min);
    if (when.tm_year == today.tm_year && when.tm_yday == today.tm_yday) return util::format(tr("Today %s"), clock.c_str());
    std::string date = util::format("%s %d", months[when.tm_mon], when.tm_mday);
    if (when.tm_year != today.tm_year) date += util::format(", %d", when.tm_year + 1900);
    return date + " " + clock;
}

bool App::isPackage(const ls::HistoryEntry& e) const {
    return !e.message && services_.packageInstaller() && util::toLower(util::extension(e.path)) == "nsp";
}

void App::openHistory() {
    historyOpen_ = true;
    history_ = core_.history();
    historyExists_.clear();
    for (const auto& e : history_) historyExists_.push_back(e.message || util::fileExists(e.path));
    historyList_ = ListView();
}

void App::historyActivate() {
    int i = historyList_.focus;
    if (i < 0 || i >= int(history_.size())) return;
    const ls::HistoryEntry& e = history_[size_t(i)];
    if (e.message) {
        messages_.push_back({e.sender, e.text, ""});
        messageScroll_ = ListView();
    } else if (!historyExists_[size_t(i)]) {
        toast(tr("This file was moved or deleted"));
    } else if (isPackage(e)) {
        historyOpen_ = false;
        offerPackage(e.path, e.sender);
    } else {
        openBrowser(util::parentPath(e.path));
        for (size_t j = 0; j < entries_.size(); j++) {
            if (entries_[j].path == e.path) {
                browserList_.focus = int(j);
                browserList_.layout(int(entries_.size()), 60, kContentH - 132);
                browserList_.reveal();
            }
        }
    }
}

void App::historyHints(std::vector<Hint>& h) {
    if (!history_.empty()) {
        const ls::HistoryEntry* e = historyList_.focus < int(history_.size()) ? &history_[size_t(historyList_.focus)] : nullptr;
        bool message = e && e->message;
        bool package = e && historyExists_[size_t(historyList_.focus)] && isPackage(*e);
        h.push_back({'A', message ? tr("Show message") : package ? tr("Install") : tr("Show in folder"), [this] { historyActivate(); }});
        h.push_back({'Y', tr("Remove"), [this] {
                         core_.removeHistory(size_t(historyList_.focus));
                         int focus = historyList_.focus;
                         openHistory();
                         historyList_.focus = focus;
                     }});
        h.push_back({'X', now_ < clearHistoryUntil_ ? tr("Press again to clear") : tr("Clear all"), [this] {
                         if (now_ < clearHistoryUntil_) {
                             core_.clearHistory();
                             openHistory();
                             clearHistoryUntil_ = 0;
                             toast(tr("History cleared. Received files were kept."));
                         } else {
                             clearHistoryUntil_ = now_ + 3000;
                         }
                     }});
    }
    h.push_back({'B', tr("Back"), [this] { historyOpen_ = false; }});
}

void App::renderHistory(Canvas& c) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;
    font_.draw(c, x0, 22, tr("History"), 32, theme::text, true);
    font_.drawRight(c, x0 + w, 30, util::format(history_.size() == 1 ? tr("%zu item") : tr("%zu items"), history_.size()), 20,
                    theme::textFaint);
    if (history_.empty()) {
        font_.drawCentered(c, x0 + w / 2, 220, tr("Files and messages you receive will show up here"), 22, theme::textDim);
        return;
    }
    int listY = 84, listH = kContentH - listY - 10, rowH = 72;
    historyList_.layout(int(history_.size()), rowH, listH);
    scrollArea(Rect{x0, listY, w, listH}, historyList_);
    c.pushClip(Rect{kContentX, listY - 6, kContentW, listH + 12});
    for (size_t i = 0; i < history_.size(); i++) {
        int y = listY + int(i) * rowH - historyList_.scroll;
        if (y + rowH < listY - 6 || y > listY + listH) continue;
        const ls::HistoryEntry& e = history_[i];
        bool focused = historyList_.focus == int(i);
        bool exists = historyExists_[i];
        int h = rowH - 10;
        c.fillRoundRect(x0, y, w, h, 14, focused ? theme::surfaceHigh : theme::surface);
        if (focused) drawFocusRing(c, x0, y, w, h, 14);
        Icon icon = e.message ? Icon::Text : fileIcon(util::mimeType(e.fileName));
        if (exists && !e.message) drawFileThumb(c, e.path, icon, x0 + 34, y + h / 2, theme::primary);
        else drawIcon(c, icon, float(x0 + 34), float(y + h / 2), 30, exists ? theme::primary : theme::textFaint);
        std::string title = e.message ? "\xE2\x80\x9C" + util::utf8Truncate(util::split(e.text, '\n').front(), 80) + "\xE2\x80\x9D"
                                      : e.fileName;
        font_.draw(c, x0 + 68, y + 8, title, 21, exists ? theme::text : theme::textDim, false, w - 330);
        std::string sub = util::format(tr("From %s"), e.sender.c_str());
        if (!e.message) sub += "  \xC2\xB7  " + util::formatSize(e.size);
        if (!exists) sub += tr("  \xC2\xB7  Moved or deleted");
        font_.draw(c, x0 + 68, y + 36, sub, 17, theme::textFaint, false, w - 330);
        font_.drawRight(c, x0 + w - 20, y + h / 2 - font_.lineHeight(18) / 2, formatWhen(e.time), 18, theme::textDim);
        int index = int(i);
        hit(Rect{x0, std::max(y, listY), w, h}, [this, index] {
            historyList_.focus = index;
            historyActivate();
        });
    }
    c.popClip();
}

} // namespace ui
