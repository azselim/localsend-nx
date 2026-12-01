#pragma once

#include <string>
#include <vector>

namespace ui {

// Encodes short text (up to 106 bytes) as a QR code, versions 1 to 5 with low error correction.
// Returns size*size modules, row by row, true for dark; empty when the text is too long.
std::vector<bool> qrEncode(const std::string& text, int& size);

} // namespace ui
