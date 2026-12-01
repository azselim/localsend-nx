#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>

#include "app.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace ui {

static constexpr int kAlbumCols = 4;
static constexpr int kTileGap = 16;
static constexpr int kHeaderH = 54;
static constexpr int kAlbumListY = 84;

static std::string albumRoot() {
#ifdef __SWITCH__
    return "sdmc:/Nintendo/Album";
#else
    const char* dir = getenv("LSNX_ALBUM");
    if (!dir) dir = getenv("LSNX_BROWSE");
    return dir ? dir : "/";
#endif
}

static int tileW() {
    return (kContentW - 2 * kMargin - (kAlbumCols - 1) * kTileGap) / kAlbumCols;
}

static int tileH() {
    return tileW() * 9 / 16;
}

// Captures are named like 2026120114302500-<title id>.jpg, starting with the capture time.
static bool parseStamp(const std::string& name, int64_t& stamp) {
    if (name.size() < 14) return false;
    int64_t v = 0;
    for (int i = 0; i < 14; i++) {
        if (name[size_t(i)] < '0' || name[size_t(i)] > '9') return false;
        v = v * 10 + (name[size_t(i)] - '0');
    }
    stamp = v;
    return true;
}

static void scanAlbum(const std::string& dir, int depth, std::vector<std::pair<std::string, bool>>& out) {
    if (depth > 6) return;
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue;
        std::string path = util::joinPath(dir, name);
        bool isDir = e->d_type == DT_DIR;
        if (e->d_type == DT_UNKNOWN) {
            struct stat st;
            if (stat(path.c_str(), &st) != 0) continue;
            isDir = S_ISDIR(st.st_mode);
        }
        if (isDir) {
            scanAlbum(path, depth + 1, out);
            continue;
        }
        std::string ext = util::toLower(util::extension(name));
        if (ext == "jpg" || ext == "jpeg" || ext == "png") out.emplace_back(path, false);
        else if (ext == "mp4") out.emplace_back(path, true);
    }
    closedir(d);
}

static std::string dayLabel(int day) {
    const char* months[] = {tr("January"), tr("February"), tr("March"), tr("April"), tr("May"), tr("June"), tr("July"),
                                   tr("August"), tr("September"), tr("October"), tr("November"), tr("December")};
    const char* weekdays[] = {tr("Sunday"), tr("Monday"), tr("Tuesday"), tr("Wednesday"), tr("Thursday"), tr("Friday"), tr("Saturday")};
    int y = day / 10000, m = day / 100 % 100, d = day % 100;
    if (m < 1 || m > 12) return tr("Unknown date");
    time_t now = time(nullptr);
    tm today = *localtime(&now);
    tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_hour = 12;
    time_t when = mktime(&t);
    tm todayNoon = today;
    todayNoon.tm_hour = 12, todayNoon.tm_min = 0, todayNoon.tm_sec = 0;
    long days = long(difftime(mktime(&todayNoon), when) / 86400.0 + 0.5);
    if (days == 0) return tr("Today");
    if (days == 1) return tr("Yesterday");
    std::string label = std::string(weekdays[t.tm_wday]) + ", " + months[m - 1] + " " + std::to_string(d);
    if (y != today.tm_year + 1900) label += ", " + std::to_string(y);
    return label;
}

void App::openAlbum() {
    albumOpen_ = true;
    if (!thumbs_) thumbs_ = std::make_unique<ThumbnailCache>(tileW(), tileH(), 96);
    loadAlbum();
}

void App::loadAlbum() {
    std::vector<std::pair<std::string, bool>> files;
    scanAlbum(albumRoot(), 0, files);
    album_.clear();
    for (const auto& f : files) {
        AlbumItem item;
        item.path = f.first;
        item.video = f.second;
        if (!parseStamp(util::baseName(f.first), item.stamp)) {
            struct stat st;
            time_t mt = stat(f.first.c_str(), &st) == 0 ? st.st_mtime : 0;
            tm t = *localtime(&mt);
            item.stamp = int64_t(t.tm_year + 1900) * 10000000000LL + int64_t(t.tm_mon + 1) * 100000000LL +
                         int64_t(t.tm_mday) * 1000000LL + t.tm_hour * 10000 + t.tm_min * 100 + t.tm_sec;
        }
        item.day = int(item.stamp / 1000000);
        album_.push_back(item);
    }
    std::sort(album_.begin(), album_.end(), [](const AlbumItem& a, const AlbumItem& b) {
        return a.stamp != b.stamp ? a.stamp > b.stamp : a.path > b.path;
    });

    albumRows_.clear();
    int y = 0;
    for (size_t i = 0; i < album_.size();) {
        AlbumRow header;
        header.day = album_[i].day;
        header.first = int(i);
        header.y = y;
        header.h = kHeaderH;
        albumRows_.push_back(header);
        y += kHeaderH;
        while (i < album_.size() && album_[i].day == header.day) {
            AlbumRow row;
            row.day = header.day;
            row.first = int(i);
            while (i < album_.size() && album_[i].day == header.day && row.count < kAlbumCols) {
                row.count++;
                i++;
            }
            row.y = y;
            row.h = tileH() + kTileGap;
            albumRows_.push_back(row);
            y += row.h;
        }
    }
    albumFocus_ = 0;
    albumScroll_ = ListView();
    albumScroll_.layout(y, 1, kContentH - kAlbumListY - 10);
}

int App::albumRowOf(int index) const {
    for (size_t r = 0; r < albumRows_.size(); r++) {
        const AlbumRow& row = albumRows_[r];
        if (row.count > 0 && index >= row.first && index < row.first + row.count) return int(r);
    }
    return -1;
}

void App::albumMove(int dx, int dy) {
    if (album_.empty()) return;
    if (dx) albumFocus_ = std::max(0, std::min(int(album_.size()) - 1, albumFocus_ + dx));
    int r = albumRowOf(albumFocus_);
    for (int step = 0; r >= 0 && step < std::abs(dy); step++) {
        int col = albumFocus_ - albumRows_[size_t(r)].first;
        int next = r + (dy > 0 ? 1 : -1);
        while (next >= 0 && next < int(albumRows_.size()) && albumRows_[size_t(next)].count == 0) next += dy > 0 ? 1 : -1;
        if (next < 0 || next >= int(albumRows_.size())) break;
        r = next;
        albumFocus_ = albumRows_[size_t(r)].first + std::min(col, albumRows_[size_t(r)].count - 1);
    }
    albumReveal();
}

void App::albumReveal() {
    int r = albumRowOf(albumFocus_);
    if (r < 0) return;
    const AlbumRow& row = albumRows_[size_t(r)];
    int top = row.y, bottom = row.y + row.h;
    // Keep the date header in view when on the first row of a day.
    if (r > 0 && albumRows_[size_t(r - 1)].count == 0) top = albumRows_[size_t(r - 1)].y;
    if (top < albumScroll_.scroll) albumScroll_.scroll = top;
    if (bottom > albumScroll_.scroll + albumScroll_.viewH) albumScroll_.scroll = bottom - albumScroll_.viewH;
    albumScroll_.scroll = std::max(0, std::min(albumScroll_.scroll, albumScroll_.maxScroll()));
}

void App::albumToggle(int index) {
    if (index < 0 || index >= int(album_.size())) return;
    BrowserEntry e;
    e.path = album_[size_t(index)].path;
    e.name = util::baseName(e.path);
    browserToggle(e);
}

bool App::albumDaySelected(int day) const {
    bool any = false;
    for (const auto& item : album_) {
        if (item.day != day) continue;
        any = true;
        if (!isSelected(item.path)) return false;
    }
    return any;
}

void App::albumToggleDay(int day) {
    bool all = albumDaySelected(day);
    for (size_t i = 0; i < album_.size(); i++) {
        if (album_[i].day == day && isSelected(album_[i].path) == all) albumToggle(int(i));
    }
}

void App::albumHints(std::vector<Hint>& h) {
    if (!album_.empty() && albumFocus_ < int(album_.size())) {
        bool selected = isSelected(album_[size_t(albumFocus_)].path);
        h.push_back({'A', selected ? tr("Unselect") : tr("Select"), [this] { albumToggle(albumFocus_); }});
        int day = album_[size_t(albumFocus_)].day;
        h.push_back({'Y', albumDaySelected(day) ? tr("Unselect day") : tr("Select day"), [this, day] { albumToggleDay(day); }});
    }
    h.push_back({'B', tr("Back"), [this] { albumOpen_ = false; }});
    h.push_back({'+', tr("Done"), [this] { albumOpen_ = false; }});
}

void App::renderAlbum(Canvas& c) {
    c.fillRect(0, 0, kRailW, kContentH, theme::scrim);
    c.fillRect(kContentX, 0, kContentW, kContentH, theme::bg);
    hit(Rect{0, 0, kScreenW, kContentH}, nullptr);
    int x0 = kContentX + kMargin, w = kContentW - 2 * kMargin;

    font_.draw(c, x0, 22, tr("Album"), 32, theme::text, true);
    std::string summary = selection_.empty() ? util::format(tr("%zu captures"), album_.size())
                                             : util::format(tr("%zu selected"), selection_.size());
    font_.drawRight(c, x0 + w, 30, summary, 20, selection_.empty() ? theme::textFaint : theme::primary);

    int listY = kAlbumListY, listH = kContentH - listY - 10;
    if (album_.empty()) {
        font_.drawCentered(c, x0 + w / 2, listY + 120, tr("No screenshots or videos in the Album yet"), 22, theme::textDim);
        return;
    }
    thumbs_->beginFrame();
    scrollArea(Rect{x0, listY, w, listH}, albumScroll_);
    c.pushClip(Rect{kContentX, listY, kContentW, listH});
    int tw = tileW(), th = tileH();
    for (const AlbumRow& row : albumRows_) {
        int y = listY + row.y - albumScroll_.scroll;
        if (y + row.h < listY || y > listY + listH) continue;
        if (row.count == 0) {
            int day = row.day;
            bool all = albumDaySelected(day);
            font_.draw(c, x0, y + 16, dayLabel(day), 22, theme::text, true);
            drawCheckCircle(c, float(x0 + w - 14), float(y + 28), 13, all);
            hit(Rect{x0, std::max(y, listY), w, kHeaderH}, [this, day] { albumToggleDay(day); });
            continue;
        }
        for (int i = 0; i < row.count; i++) {
            int index = row.first + i;
            const AlbumItem& item = album_[size_t(index)];
            int tx = x0 + i * (tw + kTileGap);
            bool selected = isSelected(item.path);
            bool focused = index == albumFocus_;
            const Image* img = item.video ? nullptr : thumbs_->get(item.path);
            if (img) {
                c.drawImage(*img, tx, y);
            } else {
                c.fillRect(tx, y, tw, th, theme::surface);
                if (!item.video) drawIcon(c, Icon::Image, float(tx + tw / 2), float(y + th / 2), 40, theme::textFaint);
            }
            if (item.video) {
                c.fillCircle(float(tx + tw / 2), float(y + th / 2), 26, withAlpha(theme::bg, 200));
                float pts[] = {float(tx + tw / 2 - 8), float(y + th / 2 - 12), float(tx + tw / 2 + 13), float(y + th / 2),
                               float(tx + tw / 2 - 8), float(y + th / 2 + 12)};
                c.fillPolygon(pts, 3, theme::text);
                font_.draw(c, tx + 10, y + th - 30, tr("Video"), 16, theme::textDim);
            }
            if (selected) {
                c.strokeRoundRect(tx, y, tw, th, 4, 4, theme::primary);
                c.fillCircle(float(tx + tw - 20), float(y + 20), 15, theme::bg);
                drawCheckCircle(c, float(tx + tw - 20), float(y + 20), 13, true);
            }
            if (focused) drawFocusRing(c, tx, y, tw, th, 6);
            hit(Rect{tx, std::max(y, listY), tw, th}, [this, index] {
                albumFocus_ = index;
                albumToggle(index);
            });
        }
    }
    c.popClip();
}

} // namespace ui
