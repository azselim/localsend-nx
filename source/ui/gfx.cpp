#include "gfx.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <png.h>
#include <turbojpeg.h>

#include "util.hpp"

namespace ui {

static inline float clamp01(float v) {
    return v < 0 ? 0 : (v > 1 ? 1 : v);
}

Color mix(Color a, Color b, float t) {
    t = clamp01(t);
    auto m = [t](uint8_t x, uint8_t y) { return uint8_t(float(x) + (float(y) - float(x)) * t + 0.5f); };
    return Color{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

bool Image::loadPng(const std::string& path) {
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path.c_str())) return false;
    image.format = PNG_FORMAT_RGBA;
    px.assign(size_t(image.width) * image.height, 0);
    if (!png_image_finish_read(&image, nullptr, px.data(), 0, nullptr)) {
        png_image_free(&image);
        px.clear();
        return false;
    }
    w = int(image.width);
    h = int(image.height);
    return true;
}

bool Image::loadPngMemory(const void* data, size_t size) {
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&image, data, size)) return false;
    image.format = PNG_FORMAT_RGBA;
    px.assign(size_t(image.width) * image.height, 0);
    if (!png_image_finish_read(&image, nullptr, px.data(), 0, nullptr)) {
        png_image_free(&image);
        px.clear();
        return false;
    }
    w = int(image.width);
    h = int(image.height);
    return true;
}

// Decodes a JPEG at the smallest DCT scale that still covers tw x th, which skips most of the decoding work.
static bool decodeJpeg(const std::string& data, int tw, int th, Image& full) {
    tjhandle tj = tjInitDecompress();
    if (!tj) return false;
    int jw = 0, jh = 0, subsamp = 0, colorspace = 0;
    auto* buf = reinterpret_cast<const unsigned char*>(data.data());
    bool ok = tjDecompressHeader3(tj, buf, (unsigned long)data.size(), &jw, &jh, &subsamp, &colorspace) == 0;
    if (ok) {
        int count = 0;
        tjscalingfactor* factors = tjGetScalingFactors(&count);
        int bestW = jw, bestH = jh;
        for (int i = 0; i < count; i++) {
            int sw = TJSCALED(jw, factors[i]), sh = TJSCALED(jh, factors[i]);
            if (sw >= tw && sh >= th && sw * sh < bestW * bestH) bestW = sw, bestH = sh;
        }
        full.w = bestW;
        full.h = bestH;
        full.px.assign(size_t(bestW) * bestH, 0);
        ok = tjDecompress2(tj, buf, (unsigned long)data.size(), reinterpret_cast<unsigned char*>(full.px.data()), bestW,
                           bestW * 4, bestH, TJPF_RGBA, TJFLAG_FASTDCT | TJFLAG_FASTUPSAMPLE) == 0;
    }
    tjDestroy(tj);
    return ok;
}

// Center crops to the thumbnail's aspect ratio, then scales to exactly tw x th.
static Image cropScaled(const Image& full, int tw, int th) {
    int cw = full.w, ch = full.h;
    if (int64_t(full.w) * th > int64_t(full.h) * tw) cw = int(int64_t(full.h) * tw / th);
    else ch = int(int64_t(full.w) * th / tw);
    Image crop;
    crop.w = std::max(1, cw);
    crop.h = std::max(1, ch);
    crop.px.resize(size_t(crop.w) * crop.h);
    int ox = (full.w - crop.w) / 2, oy = (full.h - crop.h) / 2;
    for (int y = 0; y < crop.h; y++) {
        memcpy(&crop.px[size_t(y) * crop.w], &full.px[size_t(y + oy) * full.w + ox], size_t(crop.w) * 4);
    }
    return crop.scaled(tw, th);
}

bool Image::loadThumbnail(const std::string& path, int tw, int th) {
    Image full;
    std::string ext = util::toLower(util::extension(path));
    if (ext == "png") {
        if (!full.loadPng(path)) return false;
    } else {
        std::string data;
        if (!util::readFile(path, data) || !decodeJpeg(data, tw, th, full)) return false;
    }
    if (full.empty()) return false;
    *this = cropScaled(full, tw, th);
    return !empty();
}

bool Image::loadJpegMemory(const std::string& data, int tw, int th) {
    Image full;
    if (!decodeJpeg(data, tw, th, full) || full.empty()) return false;
    *this = cropScaled(full, tw, th);
    return !empty();
}

Image Image::scaled(int nw, int nh) const {
    Image out;
    if (empty() || nw <= 0 || nh <= 0) return out;
    out.w = nw;
    out.h = nh;
    out.px.resize(size_t(nw) * nh);
    float sx = float(w) / float(nw);
    float sy = float(h) / float(nh);
    for (int y = 0; y < nh; y++) {
        float fy0 = float(y) * sy, fy1 = fy0 + sy;
        for (int x = 0; x < nw; x++) {
            float fx0 = float(x) * sx, fx1 = fx0 + sx;
            // Area average in premultiplied space.
            float r = 0, g = 0, b = 0, a = 0, total = 0;
            for (int yy = int(fy0); yy < int(std::ceil(fy1)) && yy < h; yy++) {
                float wy = std::min(fy1, float(yy + 1)) - std::max(fy0, float(yy));
                if (wy <= 0) continue;
                for (int xx = int(fx0); xx < int(std::ceil(fx1)) && xx < w; xx++) {
                    float wx = std::min(fx1, float(xx + 1)) - std::max(fx0, float(xx));
                    if (wx <= 0) continue;
                    float wgt = wx * wy;
                    uint32_t p = px[size_t(yy) * w + xx];
                    float pa = float(p >> 24) / 255.0f;
                    r += float(p & 0xFF) * pa * wgt;
                    g += float((p >> 8) & 0xFF) * pa * wgt;
                    b += float((p >> 16) & 0xFF) * pa * wgt;
                    a += pa * wgt;
                    total += wgt;
                }
            }
            uint32_t outPx = 0;
            if (total > 0 && a > 0) {
                float alpha = a / total;
                auto ch = [&](float v) { return uint32_t(std::min(255.0f, v / a + 0.5f)); };
                outPx = ch(r) | (ch(g) << 8) | (ch(b) << 16) | (uint32_t(std::min(255.0f, alpha * 255.0f + 0.5f)) << 24);
            }
            out.px[size_t(y) * nw + x] = outPx;
        }
    }
    return out;
}

Canvas::Canvas(uint32_t* pixels, int width, int height, int stride)
    : px_(pixels), width_(width), height_(height), stride_(stride), clip_{0, 0, width, height} {}

void Canvas::pushClip(Rect r) {
    clipStack_.push_back(clip_);
    int x0 = std::max(r.x, clip_.x), y0 = std::max(r.y, clip_.y);
    int x1 = std::min(r.right(), clip_.right()), y1 = std::min(r.bottom(), clip_.bottom());
    clip_ = Rect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

void Canvas::popClip() {
    if (clipStack_.empty()) return;
    clip_ = clipStack_.back();
    clipStack_.pop_back();
}

static inline uint32_t blendPixel(uint32_t dst, Color c, unsigned a) {
    unsigned ia = 255 - a;
    unsigned r = (c.r * a + (dst & 0xFF) * ia + 127) / 255;
    unsigned g = (c.g * a + ((dst >> 8) & 0xFF) * ia + 127) / 255;
    unsigned b = (c.b * a + ((dst >> 16) & 0xFF) * ia + 127) / 255;
    return r | (g << 8) | (b << 16) | 0xFF000000u;
}

static inline uint32_t packOpaque(Color c) {
    return uint32_t(c.r) | (uint32_t(c.g) << 8) | (uint32_t(c.b) << 16) | 0xFF000000u;
}

void Canvas::blend(int x, int y, Color c, float coverage) {
    if (!clip_.contains(x, y)) return;
    unsigned a = unsigned(float(c.a) * clamp01(coverage) + 0.5f);
    if (a == 0) return;
    uint32_t& d = px_[size_t(y) * stride_ + x];
    d = a >= 255 ? packOpaque(c) : blendPixel(d, c, a);
}

void Canvas::span(int y, int x0, int x1, Color c) {
    if (y < clip_.y || y >= clip_.bottom()) return;
    x0 = std::max(x0, clip_.x);
    x1 = std::min(x1, clip_.right());
    if (x0 >= x1 || c.a == 0) return;
    uint32_t* row = px_ + size_t(y) * stride_;
    if (c.a == 255) {
        std::fill(row + x0, row + x1, packOpaque(c));
    } else {
        for (int x = x0; x < x1; x++) row[x] = blendPixel(row[x], c, c.a);
    }
}

void Canvas::clear(Color c) {
    uint32_t v = packOpaque(c);
    for (int y = 0; y < height_; y++) std::fill(px_ + size_t(y) * stride_, px_ + size_t(y) * stride_ + width_, v);
}

void Canvas::fillRect(int x, int y, int w, int h, Color c) {
    for (int j = y; j < y + h; j++) span(j, x, x + w, c);
}

void Canvas::fillRoundRect(int x, int y, int w, int h, float radius, Color c) {
    if (w <= 0 || h <= 0) return;
    float r = std::min({radius, float(w) / 2.0f, float(h) / 2.0f});
    if (r < 0.5f) {
        fillRect(x, y, w, h, c);
        return;
    }
    int ri = int(std::ceil(r));
    for (int j = y; j < y + h; j++) {
        if (j < clip_.y || j >= clip_.bottom()) continue;
        float py = float(j) + 0.5f;
        float dy = 0;
        if (py < float(y) + r) dy = float(y) + r - py;
        else if (py > float(y + h) - r) dy = py - (float(y + h) - r);
        if (dy <= 0) {
            span(j, x, x + w, c);
            continue;
        }
        for (int i = 0; i < ri && i < w; i++) {
            float dx = float(x) + r - (float(x + i) + 0.5f);
            if (dx < 0) dx = 0;
            float cov = clamp01(r - std::sqrt(dx * dx + dy * dy) + 0.5f);
            blend(x + i, j, c, cov);
            if (w - 1 - i > i) blend(x + w - 1 - i, j, c, cov);
        }
        float midCov = clamp01(r - dy + 0.5f);
        if (midCov >= 1.0f) {
            span(j, x + ri, x + w - ri, c);
        } else {
            for (int i = x + ri; i < x + w - ri; i++) blend(i, j, c, midCov);
        }
    }
}

static inline float roundRectSdf(float px, float py, float cx, float cy, float hx, float hy, float r) {
    float qx = std::fabs(px - cx) - (hx - r);
    float qy = std::fabs(py - cy) - (hy - r);
    float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

void Canvas::strokeRoundRect(int x, int y, int w, int h, float radius, float thickness, Color c) {
    if (w <= 0 || h <= 0) return;
    float hx = float(w) / 2.0f, hy = float(h) / 2.0f;
    float r = std::min({radius, hx, hy});
    float cx = float(x) + hx, cy = float(y) + hy;
    int band = int(std::ceil(std::max(r, thickness))) + 2;
    auto pixel = [&](int i, int j) {
        float d = roundRectSdf(float(i) + 0.5f, float(j) + 0.5f, cx, cy, hx, hy, r);
        float cov = clamp01(0.5f - d) - clamp01(0.5f - (d + thickness));
        if (cov > 0) blend(i, j, c, cov);
    };
    for (int j = y; j < y + h; j++) {
        if (j < clip_.y || j >= clip_.bottom()) continue;
        if (j < y + band || j >= y + h - band) {
            for (int i = x; i < x + w; i++) pixel(i, j);
        } else {
            for (int i = x; i < std::min(x + band, x + w); i++) pixel(i, j);
            for (int i = std::max(x + w - band, x + band); i < x + w; i++) pixel(i, j);
        }
    }
}

void Canvas::fillCircle(float cx, float cy, float r, Color c) {
    int x0 = int(std::floor(cx - r - 1)), x1 = int(std::ceil(cx + r + 1));
    int y0 = int(std::floor(cy - r - 1)), y1 = int(std::ceil(cy + r + 1));
    for (int j = y0; j < y1; j++) {
        float dy = float(j) + 0.5f - cy;
        if (std::fabs(dy) > r + 1) continue;
        float inner = r - 1.0f;
        float half = inner > std::fabs(dy) ? std::sqrt(inner * inner - dy * dy) : -1.0f;
        int sx0 = half > 0 ? int(std::ceil(cx - half)) : x1;
        int sx1 = half > 0 ? int(std::floor(cx + half)) : x1;
        if (sx1 > sx0) span(j, sx0, sx1, c);
        for (int i = x0; i < x1; i++) {
            if (i >= sx0 && i < sx1) continue;
            float dx = float(i) + 0.5f - cx;
            float cov = clamp01(r - std::sqrt(dx * dx + dy * dy) + 0.5f);
            if (cov > 0) blend(i, j, c, cov);
        }
    }
}

void Canvas::strokeCircle(float cx, float cy, float r, float t, Color c) {
    int x0 = int(std::floor(cx - r - 1)), x1 = int(std::ceil(cx + r + 1));
    int y0 = int(std::floor(cy - r - 1)), y1 = int(std::ceil(cy + r + 1));
    for (int j = y0; j < y1; j++) {
        for (int i = x0; i < x1; i++) {
            float dx = float(i) + 0.5f - cx, dy = float(j) + 0.5f - cy;
            float d = std::sqrt(dx * dx + dy * dy);
            float cov = clamp01(r - d + 0.5f) - clamp01(r - t - d + 0.5f);
            if (cov > 0) blend(i, j, c, cov);
        }
    }
}

void Canvas::strokeArc(float cx, float cy, float r, float t, float a0, float a1, Color c) {
    const float twoPi = 6.28318530718f;
    if (a1 - a0 >= twoPi) {
        strokeCircle(cx, cy, r, t, c);
        return;
    }
    float len = std::max(0.0f, a1 - a0);
    a0 = std::fmod(a0, twoPi);
    if (a0 < 0) a0 += twoPi;
    int x0 = int(std::floor(cx - r - 1)), x1 = int(std::ceil(cx + r + 1));
    int y0 = int(std::floor(cy - r - 1)), y1 = int(std::ceil(cy + r + 1));
    for (int j = y0; j < y1; j++) {
        for (int i = x0; i < x1; i++) {
            float dx = float(i) + 0.5f - cx, dy = float(j) + 0.5f - cy;
            float d = std::sqrt(dx * dx + dy * dy);
            float cov = clamp01(r - d + 0.5f) - clamp01(r - t - d + 0.5f);
            if (cov <= 0) continue;
            float ang = std::atan2(dx, -dy);
            if (ang < 0) ang += twoPi;
            float rel = std::fmod(ang - a0 + twoPi, twoPi);
            float edge;
            if (rel <= len) {
                edge = std::min(rel, len - rel) * d;
            } else {
                edge = -std::min(rel - len, twoPi - rel) * d;
            }
            cov *= clamp01(edge + 0.5f);
            if (cov > 0) blend(i, j, c, cov);
        }
    }
}

void Canvas::line(float x0, float y0, float x1, float y1, float thickness, Color c) {
    float hw = thickness / 2.0f;
    int bx0 = int(std::floor(std::min(x0, x1) - hw - 1)), bx1 = int(std::ceil(std::max(x0, x1) + hw + 1));
    int by0 = int(std::floor(std::min(y0, y1) - hw - 1)), by1 = int(std::ceil(std::max(y0, y1) + hw + 1));
    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    for (int j = by0; j < by1; j++) {
        for (int i = bx0; i < bx1; i++) {
            float px = float(i) + 0.5f - x0, py = float(j) + 0.5f - y0;
            float t = len2 > 0 ? std::max(0.0f, std::min(1.0f, (px * vx + py * vy) / len2)) : 0;
            float dx = px - t * vx, dy = py - t * vy;
            float cov = clamp01(hw - std::sqrt(dx * dx + dy * dy) + 0.5f);
            if (cov > 0) blend(i, j, c, cov);
        }
    }
}

void Canvas::fillPolygon(const float* xy, int count, Color c) {
    if (count < 3) return;
    float minY = xy[1], maxY = xy[1];
    for (int i = 1; i < count; i++) {
        minY = std::min(minY, xy[i * 2 + 1]);
        maxY = std::max(maxY, xy[i * 2 + 1]);
    }
    // 4x vertical supersampling with fractional horizontal coverage.
    std::vector<float> xs;
    for (int j = int(std::floor(minY)); j < int(std::ceil(maxY)); j++) {
        std::vector<float> cov(size_t(width_ + 2), 0.0f);
        int lo = width_, hi = -1;
        for (int s = 0; s < 4; s++) {
            float sy = float(j) + (float(s) + 0.5f) / 4.0f;
            xs.clear();
            for (int i = 0; i < count; i++) {
                float ax = xy[i * 2], ay = xy[i * 2 + 1];
                float bx = xy[((i + 1) % count) * 2], by = xy[((i + 1) % count) * 2 + 1];
                if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) xs.push_back(ax + (sy - ay) / (by - ay) * (bx - ax));
            }
            std::sort(xs.begin(), xs.end());
            for (size_t k = 0; k + 1 < xs.size(); k += 2) {
                float a = std::max(0.0f, xs[k]), b = std::min(float(width_), xs[k + 1]);
                for (int i = int(a); i < int(std::ceil(b)); i++) {
                    float l = std::max(a, float(i)), r = std::min(b, float(i + 1));
                    if (r > l) cov[size_t(i)] += (r - l) / 4.0f;
                    lo = std::min(lo, i);
                    hi = std::max(hi, i);
                }
            }
        }
        for (int i = lo; i <= hi; i++) {
            if (cov[size_t(i)] > 0) blend(i, j, c, cov[size_t(i)]);
        }
    }
}

void Canvas::drawImage(const Image& img, int x, int y, uint8_t alpha) {
    for (int j = 0; j < img.h; j++) {
        int dy = y + j;
        if (dy < clip_.y || dy >= clip_.bottom()) continue;
        for (int i = 0; i < img.w; i++) {
            int dx = x + i;
            if (dx < clip_.x || dx >= clip_.right()) continue;
            uint32_t p = img.px[size_t(j) * img.w + i];
            unsigned a = (p >> 24) * alpha / 255;
            if (a == 0) continue;
            Color c{uint8_t(p), uint8_t(p >> 8), uint8_t(p >> 16), 255};
            uint32_t& d = px_[size_t(dy) * stride_ + dx];
            d = a >= 255 ? packOpaque(c) : blendPixel(d, c, a);
        }
    }
}

void Canvas::drawImageRotated(const Image& img, float cx, float cy, float angle) {
    if (img.empty()) return;
    if (angle == 0.0f) {
        drawImage(img, int(std::lround(cx - img.w * 0.5f)), int(std::lround(cy - img.h * 0.5f)));
        return;
    }
    float cs = std::cos(angle), sn = std::sin(angle);
    float hw = img.w * 0.5f, hh = img.h * 0.5f;
    float r = std::sqrt(hw * hw + hh * hh);
    int x0 = std::max(clip_.x, int(std::floor(cx - r))), x1 = std::min(clip_.right(), int(std::ceil(cx + r)));
    int y0 = std::max(clip_.y, int(std::floor(cy - r))), y1 = std::min(clip_.bottom(), int(std::ceil(cy + r)));
    auto texel = [&](int x, int y) -> uint32_t {
        if (x < 0 || y < 0 || x >= img.w || y >= img.h) return 0;
        return img.px[size_t(y) * img.w + x];
    };
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - cy;
            float sx = cs * dx + sn * dy + hw - 0.5f;
            float sy = -sn * dx + cs * dy + hh - 0.5f;
            float fx0 = std::floor(sx), fy0 = std::floor(sy);
            int ix = int(fx0), iy = int(fy0);
            if (ix < -1 || iy < -1 || ix >= img.w || iy >= img.h) continue;
            float fx = sx - fx0, fy = sy - fy0;
            const uint32_t s[4] = {texel(ix, iy), texel(ix + 1, iy), texel(ix, iy + 1), texel(ix + 1, iy + 1)};
            const float wgt[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
            // Interpolate with premultiplied alpha so transparent texels don't darken the edges.
            float a = 0, rr = 0, gg = 0, bb = 0;
            for (int k = 0; k < 4; k++) {
                float ta = float(s[k] >> 24) * wgt[k];
                a += ta;
                rr += float(s[k] & 0xFF) * ta;
                gg += float((s[k] >> 8) & 0xFF) * ta;
                bb += float((s[k] >> 16) & 0xFF) * ta;
            }
            if (a < 0.5f) continue;
            Color c{uint8_t(rr / a), uint8_t(gg / a), uint8_t(bb / a), 255};
            unsigned alpha = unsigned(std::min(255.0f, a + 0.5f));
            uint32_t& d = px_[size_t(y) * stride_ + x];
            d = alpha >= 255 ? packOpaque(c) : blendPixel(d, c, alpha);
        }
    }
}

void Canvas::drawMask(const uint8_t* mask, int w, int h, int pitch, int x, int y, Color c) {
    for (int j = 0; j < h; j++) {
        int dy = y + j;
        if (dy < clip_.y || dy >= clip_.bottom()) continue;
        const uint8_t* row = mask + size_t(j) * pitch;
        uint32_t* dst = px_ + size_t(dy) * stride_;
        for (int i = 0; i < w; i++) {
            int dx = x + i;
            if (dx < clip_.x || dx >= clip_.right()) continue;
            unsigned a = unsigned(row[i]) * c.a / 255;
            if (a == 0) continue;
            dst[dx] = a >= 255 ? packOpaque(c) : blendPixel(dst[dx], c, a);
        }
    }
}

} // namespace ui
