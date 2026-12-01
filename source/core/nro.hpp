#pragma once

#include <string>
#include <vector>

namespace nro {

// Application metadata from the NACP embedded in a homebrew .nro file.
struct Info {
    std::string title;
    std::string author;
    std::string version;
    std::string icon;  // JPEG, only read when asked for
};

bool readInfo(const std::string& path, Info& out, bool withIcon = false);

struct Installed {
    std::string path;
    Info info;
};

// The .nro files the Homebrew Menu lists: those in dir and one folder below it, plus extraFile if given.
std::vector<Installed> findInstalled(const std::string& dir, const std::string& extraFile);

// True when both are the same app. Homebrew has no unique id, so title and author are the best available.
bool sameApp(const Info& a, const Info& b);

// -1, 0 or 1 when both versions are dotted numbers (an optional leading "v" is allowed), otherwise 2.
int compareVersions(const std::string& a, const std::string& b);

// Where a new app is installed: dir/<title>/<title>.nro.
std::string installPath(const std::string& dir, const Info& info);

// Moves `from` to `to`, replacing an existing file only once the move is sure to work.
bool moveInto(const std::string& from, const std::string& to, std::string& error);

} // namespace nro
