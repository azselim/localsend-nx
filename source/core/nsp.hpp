#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nsp {

// A file inside an .nsp, which is a PFS0 archive. Offsets are from the start of the .nsp.
struct Entry {
    std::string name;
    uint64_t offset = 0;
    uint64_t size = 0;
};

bool readEntries(const std::string& path, std::vector<Entry>& out, std::string& error);
const Entry* findEntry(const std::vector<Entry>& entries, const std::string& name);

// Content meta types, as used by ncm.
enum MetaType : uint8_t {
    MetaApplication = 0x80,
    MetaPatch = 0x81,
    MetaAddOnContent = 0x82,
    MetaDelta = 0x83,
    MetaDataPatch = 0x84,
};

enum ContentType : uint8_t {
    ContentMeta = 0,
    ContentProgram = 1,
    ContentData = 2,
    ContentControl = 3,
    ContentHtmlDocument = 4,
    ContentLegalInformation = 5,
    ContentDeltaFragment = 6,
};

constexpr size_t kContentInfoSize = 0x18;

struct Content {
    uint8_t id[16] = {};
    uint8_t hash[32] = {};
    uint64_t size = 0;
    uint8_t type = 0;
    uint8_t raw[kContentInfoSize] = {};  // ncm's ContentInfo, copied into the installed record
};

// The packaged content meta (the .cnmt file inside a .cnmt.nca).
struct Meta {
    uint64_t id = 0;
    uint32_t version = 0;
    uint8_t type = 0;
    uint8_t header[8] = {};              // ncm's ContentMetaHeader
    std::vector<uint8_t> extendedHeader;
    std::vector<Content> contents;       // delta fragments are left out; updates install without them
};

bool parseMeta(const std::string& data, Meta& out, std::string& error);

// The title the HOME menu lists the content under, from the meta's extended header when it has one.
uint64_t applicationId(const Meta& meta);
uint64_t applicationId(uint8_t type, uint64_t id);
// Firmware version the content asks for, or 0 when it doesn't say.
uint32_t requiredSystemVersion(const Meta& meta);

// The record ncm keeps for installed content: header, extended header, then the content infos with
// the .cnmt.nca itself first. With ignoreSystemVersion the content runs on any firmware it can decrypt on.
std::string installRecord(const Meta& meta, const uint8_t metaContentId[16], uint64_t metaSize, bool ignoreSystemVersion);

// Content ids are written as 32 lowercase hex digits in file names.
std::string hexId(const uint8_t id[16]);

enum class Storage { SdCard, System };

struct InstallStatus {
    enum class State { Idle, Running, Done, Failed } state = State::Idle;
    enum class Step { Preparing, Copying, Registering } step = Step::Preparing;
    uint64_t done = 0, total = 0;   // bytes copied so far, of all content being installed
    std::string error;
    bool canceled = false;
    // The install stopped because a newer version is installed; starting again with allowDowngrade replaces it.
    bool newerInstalled = false;
    uint32_t installedVersion = 0, packageVersion = 0;
    int installed = 0, skipped = 0; // content metas; skipped ones were already installed
    std::string title;              // name the console shows, once installed
};

// What a package holds, read before installing it.
struct PackageInfo {
    std::string path;
    bool done = false;                 // the inspection finished; the fields below may still be empty
    std::vector<uint8_t> types;        // MetaType of each content meta, the main one first
    uint32_t version = 0;              // of the main content meta
    std::string title, displayVersion; // from the package's control data, or the installed game's
    std::string icon;                  // JPEG
};

// Installs an .nsp on a background thread.
class Installer {
public:
    virtual ~Installer() = default;
    // Returns false while another install is running. Stops an inspection that is still running.
    virtual bool start(const std::string& path, Storage storage, bool allowDowngrade) = 0;
    virtual InstallStatus status() const = 0;
    virtual void cancel() = 0;
    // Reads a package's name, version and icon in the background, leaving nothing installed.
    virtual void inspect(const std::string& path) {}
    virtual PackageInfo inspection() const { return {}; }
};

} // namespace nsp
