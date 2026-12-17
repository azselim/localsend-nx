#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ls {

// Last known details of a favorite device, so it can be shown and reached while discovery misses it.
struct FavoriteDevice {
    std::string fingerprint;
    std::string alias;
    std::string ip;
    uint16_t port = 53317;
    bool https = true;
    std::string deviceModel;
    std::string deviceType;
};

// A web browser that sends without being asked about; the browser keeps a secret and only its hash is stored.
struct TrustedBrowser {
    std::string hash;  // SHA-256 of the secret, in hex
    std::string name;  // such as "Chrome on Mac"
    int64_t added = 0; // unix seconds
    int64_t lastUsed = 0; // unix seconds of its last transfer, 0 if none
};

// Accept incoming transfers without asking: never, from favorite devices, or from anyone.
enum class QuickSave { Off, Favorites, On };

struct Settings {
    std::string alias;
    uint16_t port = 53317;
    QuickSave quickSave = QuickSave::Off;
    bool requirePin = false;
    std::string pin;
    std::string saveDir;
    // Subfolder for received files: "none", "sender" or "date".
    std::string saveSubfolder = "none";
    bool debugLog = false;
    // Serve HTTPS with the device certificate instead of plain HTTP.
    bool encryption = false;
    // When off, this device does not announce itself or answer discovery, but can still send.
    bool discoverable = true;
    std::string multicastGroup = "224.0.0.167";
    bool checkUpdates = true;  // look for a newer release on GitHub at startup
    bool lookupTitles = true;  // fetch names and icons of incoming game packages from api.nlib.cc
    std::string language = "system";  // a code from romfs:/lang, or "system"
    std::string lastVersion;          // the app version that ran last, for showing what's new after an update
    std::vector<FavoriteDevice> favorites;
    std::vector<TrustedBrowser> trustedBrowsers;

    bool load(const std::string& path);
    bool save(const std::string& path) const;
};

std::string randomAlias();

} // namespace ls
