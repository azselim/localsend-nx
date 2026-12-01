#include "qr.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>

namespace ui {

namespace {

// Data and error correction codewords for versions 1-5 at level L, all a single block.
const int kDataCodewords[] = {0, 19, 34, 55, 80, 108};
const int kEccCodewords[] = {0, 7, 10, 15, 20, 26};

uint8_t gfMul(uint8_t x, uint8_t y) {
    int z = 0;
    for (int i = 7; i >= 0; i--) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return uint8_t(z);
}

std::vector<uint8_t> reedSolomon(const std::vector<uint8_t>& data, int degree) {
    std::vector<uint8_t> divisor(size_t(degree), 0);
    divisor.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; i++) {
        for (int j = 0; j < degree; j++) {
            divisor[size_t(j)] = gfMul(divisor[size_t(j)], root);
            if (j + 1 < degree) divisor[size_t(j)] ^= divisor[size_t(j + 1)];
        }
        root = gfMul(root, 0x02);
    }
    std::vector<uint8_t> result(size_t(degree), 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ result[0];
        result.erase(result.begin());
        result.push_back(0);
        for (size_t i = 0; i < result.size(); i++) result[i] ^= gfMul(divisor[i], factor);
    }
    return result;
}

struct Grid {
    int size;
    std::vector<bool> dark, function;
    explicit Grid(int s) : size(s), dark(size_t(s * s)), function(size_t(s * s)) {}
    void set(int x, int y, bool d) {
        dark[size_t(y * size + x)] = d;
        function[size_t(y * size + x)] = true;
    }
    bool at(int x, int y) const { return dark[size_t(y * size + x)]; }
};

bool maskBit(int mask, int x, int y) {
    switch (mask) {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (x / 3 + y / 2) % 2 == 0;
        case 5: return x * y % 2 + x * y % 3 == 0;
        case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
        default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

void drawFormat(Grid& g, int mask) {
    int data = 1 << 3 | mask;  // level L
    int rem = data;
    for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = (data << 10 | rem) ^ 0x5412;
    auto bit = [bits](int i) { return ((bits >> i) & 1) != 0; };
    int n = g.size;
    for (int i = 0; i <= 5; i++) g.set(8, i, bit(i));
    g.set(8, 7, bit(6));
    g.set(8, 8, bit(7));
    g.set(7, 8, bit(8));
    for (int i = 9; i < 15; i++) g.set(14 - i, 8, bit(i));
    for (int i = 0; i < 8; i++) g.set(n - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; i++) g.set(8, n - 15 + i, bit(i));
    g.set(8, n - 8, true);
}

int penalty(const Grid& g) {
    int n = g.size, score = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int a = 0; a < n; a++) {
            int run = 1;
            for (int b = 1; b < n; b++) {
                bool cur = pass ? g.at(a, b) : g.at(b, a), prev = pass ? g.at(a, b - 1) : g.at(b - 1, a);
                if (cur == prev) {
                    run++;
                } else {
                    if (run >= 5) score += run - 2;
                    run = 1;
                }
            }
            if (run >= 5) score += run - 2;
        }
    }
    int darkCount = 0;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            darkCount += g.at(x, y);
            if (x + 1 < n && y + 1 < n && g.at(x, y) == g.at(x + 1, y) && g.at(x, y) == g.at(x, y + 1) &&
                g.at(x, y) == g.at(x + 1, y + 1)) {
                score += 3;
            }
        }
    }
    score += std::abs(darkCount * 20 - n * n * 10) / (n * n) * 10;
    return score;
}

} // namespace

std::vector<bool> qrEncode(const std::string& text, int& size) {
    int version = 1;
    while (version <= 5 && int(text.size()) + 2 > kDataCodewords[version]) version++;
    if (version > 5) return {};
    int capacity = kDataCodewords[version];

    // Byte mode, 8 bit length, then the data, terminator and padding.
    std::vector<bool> bits;
    auto put = [&bits](int value, int count) {
        for (int i = count - 1; i >= 0; i--) bits.push_back(((value >> i) & 1) != 0);
    };
    put(0x4, 4);
    put(int(text.size()), 8);
    for (unsigned char ch : text) put(ch, 8);
    for (int i = 0; i < 4 && int(bits.size()) < capacity * 8; i++) bits.push_back(false);
    while (bits.size() % 8) bits.push_back(false);
    std::vector<uint8_t> data;
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int j = 0; j < 8; j++) b = uint8_t(b << 1 | bits[i + size_t(j)]);
        data.push_back(b);
    }
    for (bool alt = false; int(data.size()) < capacity; alt = !alt) data.push_back(alt ? 0x11 : 0xEC);
    std::vector<uint8_t> ecc = reedSolomon(data, kEccCodewords[version]);
    data.insert(data.end(), ecc.begin(), ecc.end());

    size = 17 + 4 * version;
    Grid base(size);
    for (int i = 0; i < size; i++) {
        base.set(6, i, i % 2 == 0);
        base.set(i, 6, i % 2 == 0);
    }
    const int finders[3][2] = {{3, 3}, {size - 4, 3}, {3, size - 4}};
    for (const auto& f : finders) {
        for (int dy = -4; dy <= 4; dy++) {
            for (int dx = -4; dx <= 4; dx++) {
                int x = f[0] + dx, y = f[1] + dy;
                if (x < 0 || y < 0 || x >= size || y >= size) continue;
                int dist = std::max(std::abs(dx), std::abs(dy));
                base.set(x, y, dist != 2 && dist != 4);
            }
        }
    }
    if (version >= 2) {
        int c = size - 7;
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) base.set(c + dx, c + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
        }
    }
    drawFormat(base, 0);  // reserves the format areas

    size_t bit = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < size; vert++) {
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                bool upward = ((right + 1) & 2) == 0;
                int y = upward ? size - 1 - vert : vert;
                if (base.function[size_t(y * size + x)] || bit >= data.size() * 8) continue;
                base.dark[size_t(y * size + x)] = ((data[bit >> 3] >> (7 - (bit & 7))) & 1) != 0;
                bit++;
            }
        }
    }

    std::vector<bool> best;
    int bestScore = INT_MAX;
    for (int mask = 0; mask < 8; mask++) {
        Grid g = base;
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                if (!g.function[size_t(y * size + x)] && maskBit(mask, x, y)) g.dark[size_t(y * size + x)] = !g.at(x, y);
            }
        }
        drawFormat(g, mask);
        int score = penalty(g);
        if (score < bestScore) {
            bestScore = score;
            best = g.dark;
        }
    }
    return best;
}

} // namespace ui
