#pragma once

#include <cstdint>
#include <string>

namespace ls {

struct Settings {
    std::string alias;
    uint16_t port = 53317;
    bool quickSave = false;
    bool requirePin = false;
    std::string pin;
    std::string saveDir;
    // Subfolder for received files: "none", "sender" or "date".
    std::string saveSubfolder = "none";
    bool debugLog = false;

    bool load(const std::string& path);
    bool save(const std::string& path) const;
};

std::string randomAlias();

} // namespace ls
