#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ui {

constexpr float kPi = 3.14159265f;

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

constexpr Color rgb(uint32_t hex, uint8_t a = 255) {
    return Color{uint8_t(hex >> 16), uint8_t(hex >> 8), uint8_t(hex), a};
}

constexpr Color withAlpha(Color c, uint8_t a) {
    return Color{c.r, c.g, c.b, uint8_t(unsigned(c.a) * a / 255)};
}

Color mix(Color a, Color b, float t);

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    int right() const { return x + w; }
    int bottom() const { return y + h; }
};

// RGBA image, 8 bits per channel, stored as straight (non-premultiplied) alpha.
struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px; // R | G << 8 | B << 16 | A << 24

    bool loadPng(const std::string& path);
    bool loadPngMemory(const void* data, size_t size);
    // Loads a JPEG or PNG scaled and center-cropped to exactly w x h. JPEGs are decoded at a reduced scale.
    bool loadThumbnail(const std::string& path, int w, int h);
    bool loadJpegMemory(const std::string& data, int w, int h);
    Image scaled(int nw, int nh) const;
    bool empty() const { return w == 0 || h == 0; }
};

// Software renderer for a 32-bit RGBA framebuffer (R in the lowest byte).
class Canvas {
public:
    Canvas(uint32_t* pixels, int width, int height, int stride);

    int width() const { return width_; }
    int height() const { return height_; }
    uint32_t* pixels() { return px_; }
    int stride() const { return stride_; }

    void pushClip(Rect r);
    void popClip();
    Rect clip() const { return clip_; }

    void clear(Color c);
    void fillRect(int x, int y, int w, int h, Color c);
    void fillRoundRect(int x, int y, int w, int h, float radius, Color c);
    void strokeRoundRect(int x, int y, int w, int h, float radius, float thickness, Color c);
    void fillCircle(float cx, float cy, float r, Color c);
    void strokeCircle(float cx, float cy, float r, float thickness, Color c);
    // Arc from angle a0 to a1 in radians, clockwise from 12 o'clock.
    void strokeArc(float cx, float cy, float r, float thickness, float a0, float a1, Color c);
    void line(float x0, float y0, float x1, float y1, float thickness, Color c);
    void fillPolygon(const float* xy, int count, Color c);
    void drawImage(const Image& img, int x, int y, uint8_t alpha = 255);
    // Draws the image centered at (cx, cy), turned clockwise by `angle` radians, with bilinear filtering.
    void drawImageRotated(const Image& img, float cx, float cy, float angle);
    // Blends a coverage mask (one byte per pixel).
    void drawMask(const uint8_t* mask, int w, int h, int pitch, int x, int y, Color c);

    void blend(int x, int y, Color c, float coverage);

private:
    void span(int y, int x0, int x1, Color c);

    uint32_t* px_;
    int width_, height_, stride_;
    Rect clip_;
    std::vector<Rect> clipStack_;
};

} // namespace ui
