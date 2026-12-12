#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nsp {

// A file inside a package. Offsets are from the start of the package.
// An .nsp or .nsz is a PFS0 archive of these; an .xci is a game card image whose "secure" partition holds them.
struct Entry {
    std::string name;
    uint64_t offset = 0;
    uint64_t size = 0;
    bool gamecard = false;  // content from a game card image, marked for use from a game card
};

bool readEntries(const std::string& path, std::vector<Entry>& out, std::string& error);

// The part of an NCA's header that says whether it's used from a game card: the first 0x400 bytes.
constexpr size_t kNcaHeadSize = 0x400;
// Marks a game card NCA for use from storage, which installed content needs. `head` is still encrypted, and
// `headerKey` is the console's NCA header key. False when nothing needed changing.
bool markDownloaded(char head[kNcaHeadSize], const uint8_t headerKey[32]);
const Entry* findEntry(const std::vector<Entry>& entries, const std::string& name);

// Finds the files of a package by reading its headers in order, one piece at a time.
class Locator {
public:
    explicit Locator(uint64_t fileSize);
    // The bytes it needs next, always further into the file than the ones before. Size 0 once done or failed.
    uint64_t offset() const { return blobAt_ + blob_.size(); }
    size_t size() const;
    // Takes up to size() bytes from offset(). False once the package turned out malformed.
    bool give(const char* data, size_t size);
    bool done() const { return stage_ == Stage::Done; }
    const std::vector<Entry>& entries() const { return entries_; }  // in the package's order
    const std::string& error() const { return error_; }

private:
    enum class Stage { Detect, Pfs, Card, Root, Secure, Done, Failed };
    bool fail(const std::string& message);
    bool table(const char* magic, size_t entrySize, bool& complete);
    bool parse(size_t entrySize, bool gamecard, std::vector<Entry>& out);
    void next(uint64_t at, Stage stage);

    uint64_t fileSize_;
    Stage stage_ = Stage::Detect;
    uint64_t blobAt_ = 0;  // where the header being read starts
    std::string blob_;
    size_t want_ = 16;     // how much of it is needed
    std::vector<Entry> entries_;
    std::string error_;
};

// Reads a package in a single pass as it arrives: its headers, then the data of each file in the order it's stored.
class StreamReader {
public:
    struct Handler {
        std::function<bool(const std::vector<Entry>& entries)> header;  // sorted by offset
        std::function<bool(const Entry& e, uint64_t at, const char* data, size_t size)> data;
        std::function<bool(const Entry& e)> end;
    };
    StreamReader(uint64_t fileSize, Handler handler);
    // False once the package turned out malformed or a handler returned false.
    bool write(const char* data, size_t size);
    // Every file has been read.
    bool complete() const;
    // Why write() failed, unless a handler made it fail.
    const std::string& error() const { return error_; }

private:
    bool advance();
    bool fail(const std::string& message);

    Handler handler_;
    Locator locator_;
    std::vector<Entry> entries_;
    size_t current_ = 0;
    bool inEntry_ = false, ready_ = false, failed_ = false;
    uint64_t pos_ = 0;
    std::string error_;
};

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
    bool streaming = false;         // installing a package as it arrives, see Installer::stream
    std::string streamName;         // file name of the package being streamed
    // A streamed package is older than the installed version; it waits for Installer::answer.
    bool askDowngrade = false;
    uint32_t infoRevision = 0;      // changes when inspection() has news about the streamed package
};

// What a package holds, read before installing it.
struct PackageInfo {
    std::string path;
    bool done = false;                 // the inspection finished; the fields below may still be empty
    std::vector<uint8_t> types;        // MetaType of each content meta, the main one first
    uint32_t version = 0;              // of the main content meta
    std::string title, displayVersion; // from the package's control data, or the installed game's
    std::string icon;                  // JPEG
    std::string installedVersion;      // display version of the game as installed, if it is
    uint64_t titleId = 0;              // when known from the content rather than the name
};

// Title id and version from a package name like "Game [0100ABCD12340000][v65536].nsp". Either may be missing.
void parseFileName(const std::string& name, uint64_t& titleId, bool& hasVersion, uint32_t& version);
// The name in a package file name with the id, version and bracketed tags taken out; empty unless it has an id.
std::string titleFromFileName(const std::string& name);
// What a title id is for: a game ends in 000, its update in 800, and anything else is DLC.
uint8_t guessType(uint64_t titleId);
bool isPackageName(const std::string& name);

// A package arriving over the network, installed as its bytes come in. Destroying it before finish()
// succeeded removes whatever was copied.
class PackageStream {
public:
    virtual ~PackageStream() = default;
    // The package's bytes, in order. False once the install failed; error() says why.
    virtual bool write(const char* data, size_t size) = 0;
    // After the last byte: checks every content against its hash and installs it.
    virtual bool finish() = 0;
    virtual std::string error() const = 0;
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
    // Starts installing a package that is about to arrive; nullptr while another install is running.
    virtual std::unique_ptr<PackageStream> stream(const std::string& name, uint64_t size, Storage storage) { return nullptr; }
    // Whether a streamed package that is older than the installed version replaces it.
    virtual void answer(bool replace) {}
    virtual bool freeSpace(Storage storage, uint64_t& bytes) { return false; }
    // Reads the title and icon from one content file (an NCA) of a package that hasn't been sent yet, if it is
    // the package's control data and the console can decrypt it without the package's ticket.
    virtual bool peek(const std::string& nca, uint64_t idHint, PackageInfo& out) { return false; }
    // What can be told about a package from its name alone, with the installed game's title and icon.
    virtual PackageInfo describe(const std::string& name) {
        PackageInfo info;
        uint64_t id = 0;
        bool hasVersion = false;
        parseFileName(name, id, hasVersion, info.version);
        if (id) info.types.push_back(guessType(id));
        info.title = titleFromFileName(name);
        info.path = name;
        info.done = true;
        return info;
    }
};

} // namespace nsp
