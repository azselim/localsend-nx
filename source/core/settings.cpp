#include "settings.hpp"

#include "json.hpp"
#include "platform.hpp"
#include "util.hpp"

namespace ls {

bool Settings::load(const std::string& path) {
    std::string text;
    json::Value v;
    if (!util::readFile(path, text) || !json::parse(text, v) || !v.isObject()) return false;
    alias = v["alias"].asString(alias);
    int64_t p = v["port"].asInt(port);
    if (p > 0 && p < 65536) port = uint16_t(p);
    const json::Value& qs = v["quickSave"];
    if (qs.isBool()) quickSave = qs.asBool() ? QuickSave::On : QuickSave::Off;
    else if (qs.asString("") == "favorites") quickSave = QuickSave::Favorites;
    else if (qs.asString("") == "on") quickSave = QuickSave::On;
    requirePin = v["requirePin"].asBool(requirePin);
    pin = v["pin"].asString(pin);
    saveDir = v["saveDir"].asString(saveDir);
    saveSubfolder = v["saveSubfolder"].asString(saveSubfolder);
    debugLog = v["debugLog"].asBool(debugLog);
    encryption = v["encryption"].asBool(encryption);
    discoverable = v["discoverable"].asBool(discoverable);
    multicastGroup = v["multicastGroup"].asString(multicastGroup);
    language = v["language"].asString(language);
    checkUpdates = v["checkUpdates"].asBool(checkUpdates);
    lookupTitles = v["lookupTitles"].asBool(lookupTitles);
    lastVersion = v["lastVersion"].asString(lastVersion);
    favorites.clear();
    for (const auto& f : v["favorites"].elements()) {
        FavoriteDevice fav;
        fav.fingerprint = f["fingerprint"].asString("");
        if (fav.fingerprint.empty()) continue;
        fav.alias = f["alias"].asString("");
        fav.ip = f["ip"].asString("");
        int64_t fp = f["port"].asInt(fav.port);
        if (fp > 0 && fp < 65536) fav.port = uint16_t(fp);
        fav.https = f["https"].asBool(true);
        fav.deviceModel = f["deviceModel"].asString("");
        fav.deviceType = f["deviceType"].asString("");
        favorites.push_back(fav);
    }
    trustedBrowsers.clear();
    for (const auto& b : v["trustedBrowsers"].elements()) {
        TrustedBrowser t;
        t.hash = b["hash"].asString("");
        if (t.hash.size() != 64) continue;
        t.name = b["name"].asString("");
        t.added = b["added"].asInt(0);
        t.lastUsed = b["lastUsed"].asInt(0);
        trustedBrowsers.push_back(t);
    }
    return true;
}

bool Settings::save(const std::string& path) const {
    json::Value v = json::Value::object();
    v.set("alias", alias);
    v.set("port", int(port));
    v.set("quickSave", quickSave == QuickSave::On ? "on" : quickSave == QuickSave::Favorites ? "favorites" : "off");
    v.set("requirePin", requirePin);
    v.set("pin", pin);
    v.set("saveDir", saveDir);
    v.set("saveSubfolder", saveSubfolder);
    v.set("debugLog", debugLog);
    v.set("encryption", encryption);
    v.set("discoverable", discoverable);
    v.set("multicastGroup", multicastGroup);
    v.set("language", language);
    v.set("checkUpdates", checkUpdates);
    v.set("lookupTitles", lookupTitles);
    v.set("lastVersion", lastVersion);
    json::Value favs = json::Value::array();
    for (const auto& f : favorites) {
        json::Value fv = json::Value::object();
        fv.set("fingerprint", f.fingerprint);
        fv.set("alias", f.alias);
        fv.set("ip", f.ip);
        fv.set("port", int(f.port));
        fv.set("https", f.https);
        fv.set("deviceModel", f.deviceModel);
        fv.set("deviceType", f.deviceType);
        favs.push(fv);
    }
    v.set("favorites", favs);
    json::Value browsers = json::Value::array();
    for (const auto& b : trustedBrowsers) {
        json::Value bv = json::Value::object();
        bv.set("hash", b.hash);
        bv.set("name", b.name);
        bv.set("added", (long long)b.added);
        bv.set("lastUsed", (long long)b.lastUsed);
        browsers.push(bv);
    }
    v.set("trustedBrowsers", browsers);
    util::makeDirs(util::parentPath(path));
    return util::writeFileAtomic(path, v.dump());
}

std::string randomAlias() {
    static const char* adjectives[] = {
        "Adorable", "Beautiful", "Big", "Bright", "Clean", "Clever", "Cool", "Cute", "Cunning", "Determined",
        "Energetic", "Efficient", "Fantastic", "Fast", "Fine", "Fresh", "Good", "Gorgeous", "Great", "Handsome",
        "Hot", "Kind", "Lovely", "Mystic", "Neat", "Nice", "Patient", "Pretty", "Powerful", "Rich",
        "Secret", "Smart", "Solid", "Special", "Strategic", "Strong", "Tidy", "Wise",
    };
    static const char* fruits[] = {
        "Apple", "Avocado", "Banana", "Blackberry", "Blueberry", "Broccoli", "Carrot", "Cherry", "Coconut",
        "Grape", "Lemon", "Lettuce", "Mango", "Melon", "Mushroom", "Onion", "Orange", "Papaya", "Peach",
        "Pear", "Pineapple", "Potato", "Pumpkin", "Raspberry", "Strawberry", "Tomato",
    };
    uint32_t r[2];
    plat::randomBytes(r, sizeof(r));
    return std::string(adjectives[r[0] % (sizeof(adjectives) / sizeof(*adjectives))]) + " " +
           fruits[r[1] % (sizeof(fruits) / sizeof(*fruits))];
}

} // namespace ls
