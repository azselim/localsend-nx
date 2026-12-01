#include "protocol.hpp"

#include "util.hpp"

namespace ls {

const char* deviceTypeName(DeviceType t) {
    switch (t) {
        case DeviceType::Mobile: return "mobile";
        case DeviceType::Desktop: return "desktop";
        case DeviceType::Web: return "web";
        case DeviceType::Headless: return "headless";
        case DeviceType::Server: return "server";
    }
    return "desktop";
}

DeviceType parseDeviceType(const std::string& s) {
    std::string v = util::toLower(s);
    if (v == "mobile") return DeviceType::Mobile;
    if (v == "web") return DeviceType::Web;
    if (v == "headless") return DeviceType::Headless;
    if (v == "server") return DeviceType::Server;
    return DeviceType::Desktop;
}

json::Value DeviceInfo::toJson(Shape shape, bool announce) const {
    json::Value v = json::Value::object();
    v.set("alias", alias);
    v.set("version", version);
    if (!deviceModel.empty()) v.set("deviceModel", deviceModel);
    v.set("deviceType", deviceTypeName(deviceType));
    v.set("fingerprint", fingerprint);
    if (shape != Shape::RegisterReply) {
        v.set("port", int(port));
        v.set("protocol", https ? "https" : "http");
    }
    v.set("download", download);
    if (shape == Shape::Multicast) {
        v.set("announce", announce);
        // Protocol v1 name of the same flag.
        v.set("announcement", announce);
    }
    return v;
}

bool DeviceInfo::fromJson(const json::Value& v, DeviceInfo& out) {
    if (!v.isObject() || !v["alias"].isString()) return false;
    out.alias = v["alias"].asString();
    out.version = v["version"].asString("1.0");
    out.deviceModel = v["deviceModel"].asString("");
    out.deviceType = parseDeviceType(v["deviceType"].asString("desktop"));
    out.fingerprint = v["fingerprint"].asString("");
    if (v["port"].isNumber()) out.port = uint16_t(v["port"].asInt(kDefaultPort));
    if (v["protocol"].isString()) out.https = v["protocol"].asString() != "http";
    out.download = v["download"].asBool(false);
    return true;
}

json::Value FileDto::toJson() const {
    json::Value v = json::Value::object();
    v.set("id", id);
    v.set("fileName", fileName);
    v.set("size", (unsigned long long)size);
    v.set("fileType", fileType);
    if (!sha256.empty()) v.set("sha256", sha256);
    if (hasPreview) v.set("preview", preview);
    if (!modified.empty()) {
        json::Value meta = json::Value::object();
        meta.set("modified", modified);
        v.set("metadata", meta);
    }
    return v;
}

bool FileDto::fromJson(const json::Value& v, FileDto& out) {
    if (!v.isObject() || !v["id"].isString() || !v["fileName"].isString()) return false;
    out.id = v["id"].asString();
    out.fileName = v["fileName"].asString();
    int64_t size = v["size"].asInt(0);
    out.size = size > 0 ? uint64_t(size) : 0;
    out.fileType = v["fileType"].asString("application/octet-stream");
    out.sha256 = v["sha256"].asString("");
    out.hasPreview = v["preview"].isString();
    out.preview = v["preview"].asString("");
    out.modified = v["metadata"]["modified"].asString("");
    return true;
}

} // namespace ls
