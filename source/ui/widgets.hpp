#pragma once

#include <string>

#include "font.hpp"
#include "gfx.hpp"
#include "protocol.hpp"

namespace ui {

namespace theme {
constexpr Color bg = rgb(0x0E1514);
constexpr Color rail = rgb(0x121B1A);
constexpr Color surface = rgb(0x182421);
constexpr Color surfaceHigh = rgb(0x22302E);
constexpr Color outline = rgb(0x2D3C3A);
constexpr Color primary = rgb(0x4FD1BF);
constexpr Color primaryContainer = rgb(0x0F574E);
constexpr Color onPrimaryContainer = rgb(0xB4F5EA);
constexpr Color onPrimary = rgb(0x00201C);
constexpr Color text = rgb(0xE2EAE8);
constexpr Color textDim = rgb(0x9DADAA);
constexpr Color textFaint = rgb(0x667774);
constexpr Color danger = rgb(0xFF8E85);
constexpr Color success = rgb(0x7FE0A6);
constexpr Color hintBar = rgb(0x0A100F);
constexpr Color scrim = rgb(0x000000, 170);
} // namespace theme

enum class Icon {
    Receive, Send, Settings, File, Folder, Text, Image, Mobile, Desktop, Web, Server, Headless,
    Refresh, Check, Close, Lock, Up, Heart, HeartOutline, History, Install,
};

// `rotation` (radians, clockwise) is supported by Icon::Refresh only.
void drawIcon(Canvas& c, Icon icon, float cx, float cy, float size, Color color, float rotation = 0);
Icon deviceIcon(ls::DeviceType type);
Icon fileIcon(const std::string& fileType);

// Switch style button glyph centered at (cx, cy). `btn` is one of A B X Y L R + -.
void drawButtonGlyph(Canvas& c, Font& f, int cx, int cy, char btn, int size);
int buttonGlyphWidth(char btn, int size);

void drawProgressBar(Canvas& c, int x, int y, int w, int h, float progress, Color track, Color fill);
void drawToggle(Canvas& c, int x, int y, bool on, bool focused);
void drawSpinner(Canvas& c, float cx, float cy, float r, float thickness, uint64_t timeMs, Color color);
void drawFocusRing(Canvas& c, int x, int y, int w, int h, float radius);
void drawCheckCircle(Canvas& c, float cx, float cy, float r, bool checked);

} // namespace ui
