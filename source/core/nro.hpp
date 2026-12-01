#pragma once

#include <string>

namespace nro {

// Application metadata from the NACP embedded in a homebrew .nro file.
struct Info {
    std::string title;
    std::string author;
    std::string version;
};

bool readInfo(const std::string& path, Info& out);

} // namespace nro
