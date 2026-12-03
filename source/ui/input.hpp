#pragma once

#include <cstdint>
#include <string>

#include "nsp.hpp"

namespace ui {

enum Button : uint32_t {
    BtnA = 1u << 0,
    BtnB = 1u << 1,
    BtnX = 1u << 2,
    BtnY = 1u << 3,
    BtnL = 1u << 4,
    BtnR = 1u << 5,
    BtnZL = 1u << 6,
    BtnZR = 1u << 7,
    BtnPlus = 1u << 8,
    BtnMinus = 1u << 9,
    BtnUp = 1u << 10,
    BtnDown = 1u << 11,
    BtnLeft = 1u << 12,
    BtnRight = 1u << 13,
};

struct Input {
    uint32_t down = 0;   // pressed this frame
    uint32_t held = 0;   // currently held
    uint32_t repeat = 0; // pressed this frame or auto-repeating
    bool touching = false;
    int touchX = 0;
    int touchY = 0;
    float scroll = 0;    // right stick, positive scrolls down
};

// Adds auto-repeat for held direction buttons.
class RepeatTracker {
public:
    void apply(Input& in, uint64_t nowMs);

private:
    uint64_t since_[14] = {};
    uint64_t last_[14] = {};
};

// Platform features the UI needs.
class Services {
public:
    virtual ~Services() = default;
    // Shows the system keyboard. Returns false when the user cancels.
    virtual bool editText(const std::string& header, const std::string& initial, std::string& out, size_t maxLen,
                          bool numeric) = 0;
    // Replaces the running app's .nro with `nroPath` (the file is moved, not copied).
    virtual bool installUpdate(const std::string& nroPath, std::string& error) {
        error = "Updating isn't supported here";
        return false;
    }
    // Restarts the app after an update. Returns false if the launcher can't do that.
    virtual bool relaunch() { return false; }
    // Installs .nsp packages, where the system allows it.
    virtual nsp::Installer* packageInstaller() { return nullptr; }
};

} // namespace ui
