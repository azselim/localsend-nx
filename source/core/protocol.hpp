#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "json.hpp"

namespace ls {

constexpr const char* kProtocolVersion = "2.1";
constexpr uint16_t kDefaultPort = 53317;
constexpr const char* kMulticastGroup = "224.0.0.167";

constexpr const char* kApiRegister = "/api/localsend/v2/register";
constexpr const char* kApiInfo = "/api/localsend/v2/info";
constexpr const char* kApiPrepareUpload = "/api/localsend/v2/prepare-upload";
constexpr const char* kApiUpload = "/api/localsend/v2/upload";
constexpr const char* kApiCancel = "/api/localsend/v2/cancel";
constexpr const char* kApiPrepareDownload = "/api/localsend/v2/prepare-download";
constexpr const char* kApiDownload = "/api/localsend/v2/download";
// Not part of LocalSend: the browser page sends parts of a package here so its details show before it is sent.
constexpr const char* kApiPeek = "/api/localsend-nx/v1/peek";

enum class DeviceType { Mobile, Desktop, Web, Headless, Server };

const char* deviceTypeName(DeviceType t);
DeviceType parseDeviceType(const std::string& s);

struct DeviceInfo {
    std::string alias;
    std::string version = kProtocolVersion;
    std::string deviceModel;
    DeviceType deviceType = DeviceType::Desktop;
    std::string fingerprint;
    uint16_t port = kDefaultPort;
    bool https = true;
    bool download = false;

    enum class Shape {
        Register,     // register request body, prepare-upload "info"
        RegisterReply,// register / info response
        Multicast,    // UDP message, includes "announce"
    };
    json::Value toJson(Shape shape, bool announce = false) const;
    static bool fromJson(const json::Value& v, DeviceInfo& out);
};

struct FileDto {
    std::string id;
    std::string fileName;
    uint64_t size = 0;
    std::string fileType = "application/octet-stream";
    std::string sha256;
    std::string preview;
    bool hasPreview = false;
    std::string modified;

    json::Value toJson() const;
    static bool fromJson(const json::Value& v, FileDto& out);
};

} // namespace ls
