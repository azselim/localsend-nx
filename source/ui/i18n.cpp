#include "i18n.hpp"

#include <algorithm>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <string_view>
#include <unordered_map>

#include "json.hpp"
#include "platform.hpp"
#include "util.hpp"

namespace ui {

namespace {

struct Hash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const { return std::hash<std::string_view>()(s); }
};
using Table = std::unordered_map<std::string, std::string, Hash, std::equal_to<>>;

std::string g_dir;
std::vector<Language> g_languages = {{"en", "English"}};
std::string g_current = "en";
// Tables are never freed, so strings returned by tr() outlive a language switch.
std::vector<std::unique_ptr<Table>> g_tables;
const Table* g_active = nullptr;

std::string langPath(const std::string& code) {
    return util::joinPath(util::joinPath(g_dir, "lang"), code + ".json");
}

// The printf conversions in s, in order, so a translation can't change the arguments format() reads.
std::string conversions(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '%') continue;
        size_t j = i + 1;
        while (j < s.size() && strchr("-+ #0123456789.lz", s[j])) j++;
        if (j < s.size()) out += s.substr(i, j - i + 1) + ' ';
        i = j;
    }
    return out;
}

bool parseFile(const std::string& path, json::Value& v) {
    std::string text;
    return util::readFile(path, text) && json::parse(text, v) && v.isObject();
}

} // namespace

void initLanguages(const std::string& dir) {
    g_dir = dir;
    g_languages = {{"en", "English"}};
    DIR* d = opendir(util::joinPath(dir, "lang").c_str());
    if (!d) return;
    while (dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (util::extension(name) != "json" || name == "template.json") continue;
        std::string code = name.substr(0, name.size() - 5);
        json::Value v;
        if (code != "en" && parseFile(langPath(code), v)) g_languages.push_back({code, v["_name"].asString(code)});
    }
    closedir(d);
    std::sort(g_languages.begin() + 1, g_languages.end(),
              [](const Language& a, const Language& b) { return a.code < b.code; });
}

const std::vector<Language>& languages() {
    return g_languages;
}

void setLanguage(const std::string& requested) {
    std::string code = requested == "system" ? plat::systemLanguage() : requested;
    // "zh-TW" falls back to "zh" when there's no exact match.
    const Language* match = nullptr;
    for (const auto& l : g_languages) {
        if (l.code == code) match = &l;
    }
    if (!match) {
        std::string base = code.substr(0, code.find('-'));
        for (const auto& l : g_languages) {
            if (l.code == base) match = &l;
        }
    }
    g_current = match ? match->code : "en";
    g_active = nullptr;
    if (g_current == "en") return;
    json::Value v;
    if (!parseFile(langPath(g_current), v)) {
        g_current = "en";
        return;
    }
    auto table = std::make_unique<Table>();
    for (const auto& kv : v.members()) {
        if (!kv.second.isString() || kv.second.asString().empty()) continue;
        if (conversions(kv.first) != conversions(kv.second.asString())) continue;
        (*table)[kv.first] = kv.second.asString();
    }
    g_active = table.get();
    g_tables.push_back(std::move(table));
}

const std::string& currentLanguage() {
    return g_current;
}

const char* tr(const char* english) {
    if (!g_active) return english;
    auto it = g_active->find(std::string_view(english));
    return it == g_active->end() ? english : it->second.c_str();
}

} // namespace ui
