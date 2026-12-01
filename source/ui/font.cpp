#include "font.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include FT_MODULE_H

#include "util.hpp"

#ifdef __SWITCH__
// The portlibs FreeType registers the auto-hinter by default, which needs HarfBuzz.
// The system fonts are TrueType, so only these modules are registered.
extern "C" {
extern const FT_Module_Class tt_driver_class;
extern const FT_Module_Class sfnt_module_class;
extern const FT_Module_Class psnames_module_class;
extern const FT_Module_Class ft_smooth_renderer_class;
FT_Memory FT_New_Memory(void);
void FT_Done_Memory(FT_Memory memory);
}
#endif

namespace ui {

Font::Font() {
    FT_Library lib = nullptr;
#ifdef __SWITCH__
    FT_Memory memory = FT_New_Memory();
    if (!memory || FT_New_Library(memory, &lib) != 0) return;
    FT_Add_Module(lib, &psnames_module_class);
    FT_Add_Module(lib, &sfnt_module_class);
    FT_Add_Module(lib, &tt_driver_class);
    FT_Add_Module(lib, &ft_smooth_renderer_class);
    library_ = lib;
    memory_ = memory;
#else
    if (FT_Init_FreeType(&lib) == 0) library_ = lib;
#endif
}

Font::~Font() {
    for (void* f : faces_) FT_Done_Face(static_cast<FT_Face>(f));
    if (!library_) return;
#ifdef __SWITCH__
    FT_Done_Library(static_cast<FT_Library>(library_));
    FT_Done_Memory(static_cast<FT_Memory>(memory_));
#else
    FT_Done_FreeType(static_cast<FT_Library>(library_));
#endif
}

bool Font::addFace(const void* data, size_t size) {
    if (!library_) return false;
    FT_Face face = nullptr;
    if (FT_New_Memory_Face(static_cast<FT_Library>(library_), static_cast<const FT_Byte*>(data), FT_Long(size), 0, &face) != 0) {
        return false;
    }
    faces_.push_back(face);
    return true;
}

bool Font::addFaceFile(const std::string& path, int faceIndex) {
    if (!library_) return false;
    FT_Face face = nullptr;
    if (FT_New_Face(static_cast<FT_Library>(library_), path.c_str(), faceIndex, &face) != 0) return false;
    faces_.push_back(face);
    return true;
}

int Font::ascent(int size) {
    auto it = ascent_.find(size);
    if (it != ascent_.end()) return it->second;
    int value = size;
    if (!faces_.empty()) {
        FT_Face face = static_cast<FT_Face>(faces_[0]);
        FT_Set_Pixel_Sizes(face, 0, FT_UInt(size));
        value = int(face->size->metrics.ascender >> 6);
    }
    // Center the glyphs within the line box.
    int lh = lineHeight(size);
    int descent = 0;
    if (!faces_.empty()) descent = int(-(static_cast<FT_Face>(faces_[0])->size->metrics.descender >> 6));
    value += (lh - value - descent) / 2;
    ascent_[size] = value;
    return value;
}

const Font::Glyph& Font::glyph(uint32_t cp, int size, bool bold) {
    uint64_t key = (uint64_t(cp) << 20) | (uint64_t(size & 0x3FF) << 1) | (bold ? 1 : 0);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;

    Glyph g;
    FT_Face face = nullptr;
    FT_UInt index = 0;
    for (void* f : faces_) {
        FT_Face candidate = static_cast<FT_Face>(f);
        index = FT_Get_Char_Index(candidate, cp);
        if (index) {
            face = candidate;
            break;
        }
    }
    if (!face && !faces_.empty()) {
        face = static_cast<FT_Face>(faces_[0]);
        index = FT_Get_Char_Index(face, '?');
    }
    if (face) {
        FT_Set_Pixel_Sizes(face, 0, FT_UInt(size));
        if (FT_Load_Glyph(face, index, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) == 0) {
            if (bold && face->glyph->format == FT_GLYPH_FORMAT_OUTLINE) FT_GlyphSlot_Embolden(face->glyph);
            if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) == 0) {
                FT_Bitmap& bm = face->glyph->bitmap;
                g.width = int(bm.width);
                g.height = int(bm.rows);
                g.left = face->glyph->bitmap_left;
                g.top = face->glyph->bitmap_top;
                g.advance = int((face->glyph->advance.x + 32) >> 6);
                g.bitmap.resize(size_t(g.width) * g.height);
                for (int y = 0; y < g.height; y++) {
                    const uint8_t* src = bm.buffer + y * bm.pitch;
                    std::copy(src, src + g.width, g.bitmap.begin() + y * g.width);
                }
            }
        }
    }
    return cache_.emplace(key, std::move(g)).first->second;
}

int Font::measure(const std::string& text, int size, bool bold) {
    int w = 0;
    for (size_t i = 0; i < text.size();) {
        uint32_t cp = util::utf8Next(text, i);
        if (cp == '\n') break;
        w += glyph(cp, size, bold).advance;
    }
    return w;
}

std::string Font::ellipsize(const std::string& text, int size, int maxWidth, bool bold) {
    if (maxWidth <= 0 || measure(text, size, bold) <= maxWidth) return text;
    const std::string dots = "\xE2\x80\xA6";
    int budget = maxWidth - measure(dots, size, bold);
    int w = 0;
    size_t end = 0;
    for (size_t i = 0; i < text.size();) {
        size_t start = i;
        uint32_t cp = util::utf8Next(text, i);
        int adv = glyph(cp, size, bold).advance;
        if (w + adv > budget) {
            end = start;
            break;
        }
        w += adv;
        end = i;
    }
    return text.substr(0, end) + dots;
}

int Font::draw(Canvas& c, int x, int y, const std::string& text, int size, Color color, bool bold, int maxWidth) {
    std::string shown = maxWidth > 0 ? ellipsize(text, size, maxWidth, bold) : text;
    int baseline = y + ascent(size);
    int pen = x;
    for (size_t i = 0; i < shown.size();) {
        uint32_t cp = util::utf8Next(shown, i);
        if (cp == '\n') break;
        const Glyph& g = glyph(cp, size, bold);
        if (!g.bitmap.empty()) c.drawMask(g.bitmap.data(), g.width, g.height, g.width, pen + g.left, baseline - g.top, color);
        pen += g.advance;
    }
    return pen - x;
}

int Font::drawCentered(Canvas& c, int cx, int y, const std::string& text, int size, Color color, bool bold, int maxWidth) {
    std::string s = maxWidth > 0 ? ellipsize(text, size, maxWidth, bold) : text;
    int w = measure(s, size, bold);
    return draw(c, cx - w / 2, y, s, size, color, bold);
}

int Font::drawRight(Canvas& c, int right, int y, const std::string& text, int size, Color color, bool bold) {
    int w = measure(text, size, bold);
    return draw(c, right - w, y, text, size, color, bold);
}

std::vector<std::string> Font::wrap(const std::string& text, int size, int maxWidth, bool bold) {
    std::vector<std::string> lines;
    for (const auto& paragraph : util::split(text, '\n')) {
        std::string line;
        int lineW = 0;
        size_t i = 0;
        while (i < paragraph.size()) {
            // Take the next word with its trailing spaces, or a single CJK character.
            size_t start = i;
            uint32_t cp = util::utf8Next(paragraph, i);
            if (cp < 0x2E80 && cp != ' ') {
                while (i < paragraph.size()) {
                    size_t save = i;
                    uint32_t next = util::utf8Next(paragraph, i);
                    if (next == ' ' || next >= 0x2E80) {
                        i = save;
                        break;
                    }
                }
            }
            while (i < paragraph.size() && paragraph[i] == ' ') i++;
            std::string word = paragraph.substr(start, i - start);
            int wordW = measure(word, size, bold);
            if (lineW + wordW > maxWidth && !line.empty()) {
                lines.push_back(line);
                line.clear();
                lineW = 0;
            }
            // Break words that are wider than a whole line.
            while (wordW > maxWidth) {
                std::string part = ellipsize(word, size, maxWidth, bold);
                size_t cut = part.size() >= 3 ? part.size() - 3 : 0;
                if (cut == 0) cut = 1;
                lines.push_back(word.substr(0, cut));
                word = word.substr(cut);
                wordW = measure(word, size, bold);
            }
            line += word;
            lineW += wordW;
        }
        lines.push_back(line);
    }
    return lines;
}

} // namespace ui
