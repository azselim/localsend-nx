#include "widgets.hpp"

#include <cmath>

#include "input.hpp"
#include "util.hpp"

namespace ui {

void RepeatTracker::apply(Input& in, uint64_t now) {
    in.repeat = in.down;
    for (int i = 0; i < 14; i++) {
        uint32_t bit = 1u << i;
        bool direction = bit & (BtnUp | BtnDown | BtnLeft | BtnRight);
        if (!direction) continue;
        if (in.down & bit) {
            since_[i] = now;
            last_[i] = now;
        } else if (in.held & bit) {
            if (now - since_[i] > 380 && now - last_[i] > 70) {
                in.repeat |= bit;
                last_[i] = now;
            }
        }
    }
}

Icon deviceIcon(ls::DeviceType type) {
    switch (type) {
        case ls::DeviceType::Mobile: return Icon::Mobile;
        case ls::DeviceType::Web: return Icon::Web;
        case ls::DeviceType::Server: return Icon::Server;
        case ls::DeviceType::Headless: return Icon::Headless;
        case ls::DeviceType::Desktop: return Icon::Desktop;
    }
    return Icon::Desktop;
}

Icon fileIcon(const std::string& fileType) {
    if (util::startsWith(fileType, "image/") || util::startsWith(fileType, "video/")) return Icon::Image;
    if (util::startsWith(fileType, "text/")) return Icon::Text;
    return Icon::File;
}

void drawIcon(Canvas& c, Icon icon, float cx, float cy, float s, Color col, float rotation) {
    float t = std::max(1.5f, s * 0.085f);
    switch (icon) {
        case Icon::Receive: {
            // Wi-Fi: a dot with three arcs fanning upward.
            float oy = cy + s * 0.3f;
            c.fillCircle(cx, oy - s * 0.02f, s * 0.08f, col);
            for (int i = 1; i <= 3; i++) {
                c.strokeArc(cx, oy, s * (0.06f + 0.19f * float(i)), s * 0.1f, -kPi / 4.0f, kPi / 4.0f, col);
            }
            break;
        }
        case Icon::Send: {
            // Paper plane pointing right, from the 24x24 Material "send" outline.
            const float shape[] = {2, 21, 23, 12, 2, 3, 2, 10, 17, 12, 2, 14};
            float pts[12];
            for (int i = 0; i < 12; i += 2) {
                pts[i] = cx + (shape[i] - 12.5f) * s / 26.0f;
                pts[i + 1] = cy + (shape[i + 1] - 12.0f) * s / 26.0f;
            }
            c.fillPolygon(pts, 6, col);
            break;
        }
        case Icon::Settings: {
            c.strokeCircle(cx, cy, s * 0.24f, s * 0.11f, col);
            for (int i = 0; i < 8; i++) {
                float a = float(i) * kPi / 4.0f;
                float dx = std::sin(a), dy = -std::cos(a);
                c.line(cx + dx * s * 0.26f, cy + dy * s * 0.26f, cx + dx * s * 0.37f, cy + dy * s * 0.37f, s * 0.12f, col);
            }
            break;
        }
        case Icon::File: {
            float x0 = cx - s * 0.26f, x1 = cx + s * 0.26f, y0 = cy - s * 0.36f, y1 = cy + s * 0.36f, f = s * 0.16f;
            c.line(x0, y0, x1 - f, y0, t, col);
            c.line(x1 - f, y0, x1, y0 + f, t, col);
            c.line(x1, y0 + f, x1, y1, t, col);
            c.line(x1, y1, x0, y1, t, col);
            c.line(x0, y1, x0, y0, t, col);
            c.line(x1 - f, y0, x1 - f, y0 + f, t * 0.8f, col);
            c.line(x1 - f, y0 + f, x1, y0 + f, t * 0.8f, col);
            break;
        }
        case Icon::Folder: {
            int x = int(cx - s * 0.38f), y = int(cy - s * 0.28f), w = int(s * 0.76f), h = int(s * 0.58f);
            c.fillRoundRect(x, y, int(w * 0.42f), int(s * 0.2f), s * 0.05f, col);
            c.fillRoundRect(x, y + int(s * 0.08f), w, h - int(s * 0.04f), s * 0.07f, col);
            break;
        }
        case Icon::Text: {
            for (int i = 0; i < 4; i++) {
                float y = cy - s * 0.27f + float(i) * s * 0.18f;
                float w = i == 3 ? s * 0.34f : s * 0.6f;
                c.line(cx - s * 0.3f, y, cx - s * 0.3f + w, y, t, col);
            }
            break;
        }
        case Icon::Image: {
            int x = int(cx - s * 0.38f), y = int(cy - s * 0.3f), w = int(s * 0.76f), h = int(s * 0.6f);
            c.strokeRoundRect(x, y, w, h, s * 0.08f, t, col);
            float pts[] = {cx - s * 0.3f, cy + s * 0.22f, cx - s * 0.08f, cy - s * 0.04f, cx + s * 0.06f, cy + s * 0.1f,
                           cx + s * 0.14f, cy + s * 0.02f, cx + s * 0.3f, cy + s * 0.22f};
            c.fillPolygon(pts, 5, col);
            c.fillCircle(cx + s * 0.16f, cy - s * 0.14f, s * 0.06f, col);
            break;
        }
        case Icon::Mobile: {
            int w = int(s * 0.44f), h = int(s * 0.74f);
            c.strokeRoundRect(int(cx) - w / 2, int(cy) - h / 2, w, h, s * 0.09f, t, col);
            c.line(cx - s * 0.06f, cy + s * 0.26f, cx + s * 0.06f, cy + s * 0.26f, t, col);
            break;
        }
        case Icon::Desktop: {
            int w = int(s * 0.78f), h = int(s * 0.5f);
            c.strokeRoundRect(int(cx) - w / 2, int(cy - s * 0.34f), w, h, s * 0.06f, t, col);
            c.line(cx, cy + s * 0.16f, cx, cy + s * 0.3f, t, col);
            c.line(cx - s * 0.18f, cy + s * 0.32f, cx + s * 0.18f, cy + s * 0.32f, t, col);
            break;
        }
        case Icon::Web: {
            c.strokeCircle(cx, cy, s * 0.36f, t, col);
            c.line(cx - s * 0.34f, cy, cx + s * 0.34f, cy, t * 0.8f, col);
            c.strokeArc(cx + s * 0.32f, cy, s * 0.42f, t * 0.8f, kPi * 1.25f, kPi * 1.75f, col);
            c.strokeArc(cx - s * 0.32f, cy, s * 0.42f, t * 0.8f, kPi * 0.25f, kPi * 0.75f, col);
            break;
        }
        case Icon::Server: {
            int w = int(s * 0.7f), h = int(s * 0.3f);
            c.strokeRoundRect(int(cx) - w / 2, int(cy - s * 0.34f), w, h, s * 0.06f, t, col);
            c.strokeRoundRect(int(cx) - w / 2, int(cy + s * 0.04f), w, h, s * 0.06f, t, col);
            c.fillCircle(cx + s * 0.2f, cy - s * 0.19f, s * 0.04f, col);
            c.fillCircle(cx + s * 0.2f, cy + s * 0.19f, s * 0.04f, col);
            break;
        }
        case Icon::Headless: {
            int w = int(s * 0.78f), h = int(s * 0.6f);
            c.strokeRoundRect(int(cx) - w / 2, int(cy) - h / 2, w, h, s * 0.07f, t, col);
            c.line(cx - s * 0.22f, cy - s * 0.1f, cx - s * 0.08f, cy, t, col);
            c.line(cx - s * 0.08f, cy, cx - s * 0.22f, cy + s * 0.1f, t, col);
            c.line(cx, cy + s * 0.12f, cx + s * 0.18f, cy + s * 0.12f, t, col);
            break;
        }
        case Icon::Refresh: {
            float a0 = std::fmod(kPi * 0.35f + rotation + 4.0f * kPi, 2.0f * kPi);
            c.strokeArc(cx, cy, s * 0.32f, t, a0, a0 + kPi * 1.5f, col);
            float ax = std::sin(kPi * 1.85f) * (s * 0.28f), ay = -std::cos(kPi * 1.85f) * (s * 0.28f);
            float pts[] = {ax - s * 0.02f, ay - s * 0.2f, ax + s * 0.2f, ay - s * 0.02f, ax - s * 0.04f, ay + s * 0.06f};
            float cs = std::cos(rotation), sn = std::sin(rotation);
            for (int i = 0; i < 6; i += 2) {
                float px = pts[i], py = pts[i + 1];
                pts[i] = cx + px * cs - py * sn;
                pts[i + 1] = cy + px * sn + py * cs;
            }
            c.fillPolygon(pts, 3, col);
            break;
        }
        case Icon::Check: {
            c.line(cx - s * 0.28f, cy + s * 0.02f, cx - s * 0.08f, cy + s * 0.22f, t * 1.2f, col);
            c.line(cx - s * 0.08f, cy + s * 0.22f, cx + s * 0.3f, cy - s * 0.2f, t * 1.2f, col);
            break;
        }
        case Icon::Close: {
            c.line(cx - s * 0.24f, cy - s * 0.24f, cx + s * 0.24f, cy + s * 0.24f, t * 1.2f, col);
            c.line(cx + s * 0.24f, cy - s * 0.24f, cx - s * 0.24f, cy + s * 0.24f, t * 1.2f, col);
            break;
        }
        case Icon::Lock: {
            int w = int(s * 0.56f), h = int(s * 0.42f);
            c.fillRoundRect(int(cx) - w / 2, int(cy - s * 0.04f), w, h, s * 0.07f, col);
            c.strokeArc(cx, cy - s * 0.06f, s * 0.18f, t, -kPi * 0.5f, kPi * 0.5f, col);
            c.line(cx - s * 0.18f + t / 2, cy - s * 0.06f, cx - s * 0.18f + t / 2, cy, t, col);
            c.line(cx + s * 0.18f - t / 2, cy - s * 0.06f, cx + s * 0.18f - t / 2, cy, t, col);
            break;
        }
        case Icon::Heart:
        case Icon::HeartOutline: {
            // Classic parametric heart curve, scaled from its 32 unit width.
            constexpr int n = 48;
            float pts[n * 2];
            for (int i = 0; i < n; i++) {
                float a = float(i) * 2.0f * kPi / float(n);
                float hx = 16.0f * std::pow(std::sin(a), 3.0f);
                float hy = 13.0f * std::cos(a) - 5.0f * std::cos(2 * a) - 2.0f * std::cos(3 * a) - std::cos(4 * a);
                pts[i * 2] = cx + hx * s / 40.0f;
                pts[i * 2 + 1] = cy - (hy + 2.0f) * s / 40.0f;
            }
            if (icon == Icon::Heart) {
                c.fillPolygon(pts, n, col);
            } else {
                for (int i = 0; i < n; i++) {
                    int j = (i + 1) % n;
                    c.line(pts[i * 2], pts[i * 2 + 1], pts[j * 2], pts[j * 2 + 1], t, col);
                }
            }
            break;
        }
        case Icon::History: {
            c.strokeCircle(cx, cy, s * 0.36f, t, col);
            c.line(cx, cy, cx, cy - s * 0.22f, t, col);
            c.line(cx, cy, cx + s * 0.15f, cy + s * 0.1f, t, col);
            break;
        }
        case Icon::Up: {
            c.line(cx, cy + s * 0.3f, cx, cy - s * 0.28f, t, col);
            c.line(cx - s * 0.22f, cy - s * 0.06f, cx, cy - s * 0.3f, t, col);
            c.line(cx + s * 0.22f, cy - s * 0.06f, cx, cy - s * 0.3f, t, col);
            break;
        }
        case Icon::Install: {
            c.line(cx, cy - s * 0.34f, cx, cy + s * 0.1f, t, col);
            c.line(cx - s * 0.2f, cy - s * 0.08f, cx, cy + s * 0.12f, t, col);
            c.line(cx + s * 0.2f, cy - s * 0.08f, cx, cy + s * 0.12f, t, col);
            c.line(cx - s * 0.32f, cy + s * 0.32f, cx + s * 0.32f, cy + s * 0.32f, t, col);
            break;
        }
    }
}

int buttonGlyphWidth(char btn, int size) {
    return (btn == 'L' || btn == 'R') ? size * 3 / 2 : size;
}

void drawButtonGlyph(Canvas& c, Font& f, int cx, int cy, char btn, int size) {
    Color fill = rgb(0xE6ECEB);
    Color ink = rgb(0x0E1514);
    float r = float(size) / 2.0f;
    if (btn == 'L' || btn == 'R') {
        int w = buttonGlyphWidth(btn, size);
        c.fillRoundRect(cx - w / 2, cy - size / 2, w, size, r * 0.6f, fill);
    } else {
        c.fillCircle(float(cx), float(cy), r, fill);
    }
    if (btn == '+') {
        c.line(float(cx) - r * 0.45f, float(cy), float(cx) + r * 0.45f, float(cy), r * 0.22f, ink);
        c.line(float(cx), float(cy) - r * 0.45f, float(cx), float(cy) + r * 0.45f, r * 0.22f, ink);
        return;
    }
    if (btn == '-') {
        c.line(float(cx) - r * 0.45f, float(cy), float(cx) + r * 0.45f, float(cy), r * 0.22f, ink);
        return;
    }
    std::string label(1, btn);
    int textSize = size * 7 / 10;
    f.drawCentered(c, cx, cy - f.lineHeight(textSize) / 2, label, textSize, ink, true);
}

void drawProgressBar(Canvas& c, int x, int y, int w, int h, float progress, Color track, Color fill) {
    progress = std::max(0.0f, std::min(1.0f, progress));
    c.fillRoundRect(x, y, w, h, float(h) / 2.0f, track);
    int fw = int(float(w) * progress + 0.5f);
    if (fw > 0) c.fillRoundRect(x, y, std::max(fw, h), h, float(h) / 2.0f, fill);
}

void drawToggle(Canvas& c, int x, int y, bool on, bool focused) {
    int w = 56, h = 32;
    if (on) {
        c.fillRoundRect(x, y, w, h, 16, theme::primary);
        c.fillCircle(float(x + w - 16), float(y + 16), 11, theme::onPrimary);
    } else {
        c.fillRoundRect(x, y, w, h, 16, theme::surfaceHigh);
        c.strokeRoundRect(x, y, w, h, 16, 2, theme::textFaint);
        c.fillCircle(float(x + 16), float(y + 16), 8, theme::textDim);
    }
    (void)focused;
}

void drawSpinner(Canvas& c, float cx, float cy, float r, float thickness, uint64_t timeMs, Color color) {
    float phase = float(timeMs % 1200) / 1200.0f * 2.0f * kPi;
    float sweep = kPi * (0.6f + 0.5f * std::sin(float(timeMs % 2400) / 2400.0f * 2.0f * kPi));
    c.strokeArc(cx, cy, r, thickness, phase, phase + sweep, color);
}

void drawFocusRing(Canvas& c, int x, int y, int w, int h, float radius) {
    c.strokeRoundRect(x - 4, y - 4, w + 8, h + 8, radius + 4, 3, theme::primary);
}

void drawCheckCircle(Canvas& c, float cx, float cy, float r, bool checked) {
    if (checked) {
        c.fillCircle(cx, cy, r, theme::primary);
        drawIcon(c, Icon::Check, cx, cy, r * 1.5f, theme::onPrimary);
    } else {
        c.strokeCircle(cx, cy, r, 2.0f, theme::textFaint);
    }
}

} // namespace ui
