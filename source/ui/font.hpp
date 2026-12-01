#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "gfx.hpp"

namespace ui {

class Font {
public:
    Font();
    ~Font();
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    // Faces are tried in the order they were added when a glyph is missing.
    bool addFace(const void* data, size_t size);
    bool addFaceFile(const std::string& path, int faceIndex = 0);
    bool ready() const { return !faces_.empty(); }

    int lineHeight(int size) const { return size * 13 / 10; }
    int measure(const std::string& text, int size, bool bold = false);
    // Draws a single line with its top at `y`. Text wider than maxWidth is ellipsized.
    int draw(Canvas& c, int x, int y, const std::string& text, int size, Color color, bool bold = false, int maxWidth = 0);
    int drawCentered(Canvas& c, int cx, int y, const std::string& text, int size, Color color, bool bold = false, int maxWidth = 0);
    int drawRight(Canvas& c, int right, int y, const std::string& text, int size, Color color, bool bold = false);
    std::string ellipsize(const std::string& text, int size, int maxWidth, bool bold = false);
    std::vector<std::string> wrap(const std::string& text, int size, int maxWidth, bool bold = false);

private:
    struct Glyph {
        std::vector<uint8_t> bitmap;
        int width = 0, height = 0, left = 0, top = 0, advance = 0;
    };
    const Glyph& glyph(uint32_t cp, int size, bool bold);
    int ascent(int size);

    void* library_ = nullptr;
#ifdef __SWITCH__
    void* memory_ = nullptr;
#endif
    std::vector<void*> faces_;
    std::vector<std::vector<uint8_t>> faceData_;
    std::unordered_map<uint64_t, Glyph> cache_;
    std::unordered_map<int, int> ascent_;
};

} // namespace ui
