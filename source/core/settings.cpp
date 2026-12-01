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
    quickSave = v["quickSave"].asBool(quickSave);
    requirePin = v["requirePin"].asBool(requirePin);
    pin = v["pin"].asString(pin);
    saveDir = v["saveDir"].asString(saveDir);
    saveSubfolder = v["saveSubfolder"].asString(saveSubfolder);
    debugLog = v["debugLog"].asBool(debugLog);
    return true;
}

bool Settings::save(const std::string& path) const {
    json::Value v = json::Value::object();
    v.set("alias", alias);
    v.set("port", int(port));
    v.set("quickSave", quickSave);
    v.set("requirePin", requirePin);
    v.set("pin", pin);
    v.set("saveDir", saveDir);
    v.set("saveSubfolder", saveSubfolder);
    v.set("debugLog", debugLog);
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
