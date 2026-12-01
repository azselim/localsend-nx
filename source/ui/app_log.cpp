#include "app.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

static constexpr int kLogFont = 16;

void App::openLog() {
    logOpen_ = true;
    logLines_ = core_.logLines();
    logWrapped_.clear();
    int w = kContentW - 2 * kMargin - 32;
    for (const auto& line : logLines_) {
        for (auto& part : font_.wrap(line, kLogFont, w)) logWrapped_.push_back(part);
    }
    logScroll_ = ListView();
    logScroll_.layout(int(logWrapped_.size()), font_.lineHeight(kLogFont), kContentH - 84 - 10);
    // Newest lines are at the bottom.
    logScroll_.scroll = logScroll_.maxScroll();
}

void App::renderLog(Canvas& c) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;
    font_.draw(c, x0, 22, tr("Log"), 32, theme::text, true);
    font_.drawRight(c, x0 + w, 30, util::format(tr("Last %zu events"), logLines_.size()), 20, theme::textFaint);
    int listY = 84, listH = kContentH - listY - 10, lh = font_.lineHeight(kLogFont);
    c.fillRoundRect(x0, listY, w, listH, 14, theme::surface);
    logScroll_.layout(int(logWrapped_.size()), lh, listH - 24);
    scrollArea(Rect{x0, listY, w, listH}, logScroll_);
    c.pushClip(Rect{x0, listY + 12, w, listH - 24});
    for (size_t i = 0; i < logWrapped_.size(); i++) {
        int y = listY + 12 + int(i) * lh - logScroll_.scroll;
        if (y + lh < listY || y > listY + listH) continue;
        font_.draw(c, x0 + 16, y, logWrapped_[i], kLogFont, theme::textDim);
    }
    c.popClip();
}

} // namespace ui
