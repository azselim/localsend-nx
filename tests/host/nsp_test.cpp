// Checks the .nsp container and content meta parsing against packages built here.
//
//   make -f Makefile.host test

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "nsp.hpp"
#include "util.hpp"

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failures++;
}

void put(std::string& s, size_t at, uint64_t v, int bytes) {
    if (s.size() < at + size_t(bytes)) s.resize(at + size_t(bytes));
    for (int i = 0; i < bytes; i++) s[at + size_t(i)] = char(v >> (8 * i));
}

std::string pfs0(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string names;
    std::vector<uint32_t> nameAt;
    for (const auto& f : files) {
        nameAt.push_back(uint32_t(names.size()));
        names += f.first + '\0';
    }
    while (names.size() % 16) names += '\0';
    std::string out("PFS0", 4);
    put(out, 4, files.size(), 4);
    put(out, 8, names.size(), 4);
    put(out, 12, 0, 4);
    uint64_t offset = 0;
    for (size_t i = 0; i < files.size(); i++) {
        size_t e = 16 + i * 0x18;
        put(out, e, offset, 8);
        put(out, e + 8, files[i].second.size(), 8);
        put(out, e + 16, nameAt[i], 4);
        put(out, e + 20, 0, 4);
        offset += files[i].second.size();
    }
    out += names;
    for (const auto& f : files) out += f.second;
    return out;
}

// A packaged patch meta with a program, a delta fragment and a control content.
std::string patchMeta() {
    std::string m;
    put(m, 0, 0x0100ABCD00000800ull, 8);
    put(m, 8, 0x30000, 4);
    put(m, 0xC, nsp::MetaPatch, 1);
    put(m, 0xE, 0x18, 2);  // extended header size
    put(m, 0x10, 3, 2);    // content count
    put(m, 0x14, 0, 1);
    put(m, 0x15, 0, 1);
    put(m, 0x18, 0, 8);
    // Extended header: application id, required system version, extended data size, reserved.
    put(m, 0x20, 0x0100ABCD00000000ull, 8);
    put(m, 0x28, 0x10000000u, 4);
    put(m, 0x2C, 0, 4);
    put(m, 0x30, 0, 8);
    const uint8_t types[] = {nsp::ContentProgram, nsp::ContentDeltaFragment, nsp::ContentControl};
    for (int i = 0; i < 3; i++) {
        size_t at = 0x38 + size_t(i) * 0x38;
        for (int b = 0; b < 32; b++) put(m, at + size_t(b), uint8_t(0xA0 + i), 1);
        for (int b = 0; b < 16; b++) put(m, at + 0x20 + size_t(b), uint8_t(0x10 * (i + 1) + b), 1);
        put(m, at + 0x30, 0x123456789ull + uint64_t(i), 5);
        put(m, at + 0x35, 0, 1);
        put(m, at + 0x36, types[i], 1);
        put(m, at + 0x37, 0, 1);
    }
    return m;
}

} // namespace

int main() {
    std::string dir = "build-host/nsp-data";
    util::makeDirs(dir);

    std::string path = util::joinPath(dir, "sample.nsp");
    std::string data = pfs0({{"0123456789abcdef0123456789abcdef.cnmt.nca", std::string(100, 'm')},
                             {"00112233445566778899aabbccddeeff.nca", std::string(3000, 'p')},
                             {"0100abcd000008000000000000000004.tik", std::string(0x2C0, 't')}});
    util::writeFileAtomic(path, data);
    std::vector<nsp::Entry> entries;
    std::string error;
    check(nsp::readEntries(path, entries, error), "reads a package");
    if (!error.empty()) printf("      %s\n", error.c_str());
    check(entries.size() == 3, "finds every file");
    if (entries.size() == 3) {
        check(entries[0].name == "0123456789abcdef0123456789abcdef.cnmt.nca", "reads file names");
        check(data.compare(size_t(entries[1].offset), 3000, std::string(3000, 'p')) == 0, "file offsets point at the data");
        check(entries[2].size == 0x2C0, "file sizes");
    }
    check(nsp::findEntry(entries, "00112233445566778899AABBCCDDEEFF.nca") != nullptr, "finds files ignoring case");

    // The same package read as it would arrive over the network, in pieces of different sizes.
    auto stream = [](const std::string& bytes, size_t piece, std::vector<std::pair<std::string, std::string>>& files, bool& complete,
                     uint64_t declared = 0) {
        files.clear();
        nsp::StreamReader::Handler h;
        h.data = [&](const nsp::Entry& e, uint64_t at, const char* d, size_t n) {
            if (files.empty() || files.back().first != e.name) files.push_back({e.name, ""});
            if (at != files.back().second.size()) return false;
            files.back().second.append(d, n);
            return true;
        };
        h.end = [&](const nsp::Entry& e) {
            if (files.empty() || files.back().first != e.name) files.push_back({e.name, ""});
            files.back().first += " (end)";
            return true;
        };
        nsp::StreamReader reader(declared ? declared : bytes.size(), h);
        bool ok = true;
        for (size_t at = 0; ok && at < bytes.size(); at += piece) ok = reader.write(bytes.data() + at, std::min(piece, bytes.size() - at));
        complete = reader.complete();
        return ok;
    };
    std::string withEmpty = pfs0({{"a.nca", std::string(5000, 'a')}, {"empty.xml", ""}, {"b.tik", std::string(300, 'b')}});
    bool allPieces = true;
    for (size_t piece : {size_t(1), size_t(7), size_t(64), size_t(4096), withEmpty.size()}) {
        std::vector<std::pair<std::string, std::string>> files;
        bool complete = false;
        bool ok = stream(withEmpty, piece, files, complete);
        allPieces = allPieces && ok && complete && files.size() == 3 && files[0].first == "a.nca (end)" &&
                    files[0].second == std::string(5000, 'a') && files[1].first == "empty.xml (end)" && files[1].second.empty() &&
                    files[2].first == "b.tik (end)" && files[2].second == std::string(300, 'b');
    }
    check(allPieces, "streams every file in order, whatever the piece size");
    {
        // Swapping the first two table entries lists the files out of their stored order.
        std::string swapped = withEmpty;
        std::string first = swapped.substr(16, 0x18);
        swapped.replace(16, 0x18, swapped.substr(16 + 0x18, 0x18));
        swapped.replace(16 + 0x18, 0x18, first);
        std::vector<std::pair<std::string, std::string>> files;
        bool complete = false;
        check(stream(swapped, 100, files, complete) && complete && files.size() == 3 && files[0].first == "a.nca (end)",
              "streams files in stored order, not table order");
    }
    {
        std::vector<std::pair<std::string, std::string>> files;
        bool complete = true;
        bool ok = stream(withEmpty.substr(0, withEmpty.size() - 50), 512, files, complete, withEmpty.size());
        check(ok && !complete, "a cut off stream isn't complete");
        check(!stream(std::string("PK\x03\x04 not a package at all, really not"), 8, files, complete), "rejects other streams");
    }

    {
        uint64_t id = 0;
        bool hasVersion = false;
        uint32_t version = 0;
        nsp::parseFileName("Super Game [0100ABCD12340800][v196608] (US).nsp", id, hasVersion, version);
        check(id == 0x0100ABCD12340800ull && hasVersion && version == 196608, "title id and version from a package name");
        check(nsp::guessType(id) == nsp::MetaPatch && nsp::guessType(0x0100ABCD12340000ull) == nsp::MetaApplication &&
                  nsp::guessType(0x0100ABCD12341001ull) == nsp::MetaAddOnContent,
              "content type from a title id");
        nsp::parseFileName("plain name [JP].nsp", id, hasVersion, version);
        check(id == 0 && !hasVersion, "names without ids");
        check(nsp::isPackageName("a.NSP") && !nsp::isPackageName("a.nsz") && !nsp::isPackageName("nsp"), "recognizes package names");

        nsp::parseFileName("SMO_0100000000010000_v0.nsp", id, hasVersion, version);
        check(id == 0x0100000000010000ull && hasVersion && version == 0, "ids and versions outside brackets");
        nsp::parseFileName("0100000000010800 v196608.nsp", id, hasVersion, version);
        check(id == 0x0100000000010800ull && hasVersion && version == 196608, "a bare id");
        nsp::parseFileName("Game v1.2.0 0200000000010000.nsp", id, hasVersion, version);
        check(id == 0 && !hasVersion, "ignores display versions and ids that don't start with 01");
        nsp::parseFileName("x01000000000100001.nsp", id, hasVersion, version);
        check(id == 0, "ignores longer hex runs");

        check(nsp::titleFromFileName("Super Mario Odyssey [0100000000010000][v0] (US).nsp") == "Super Mario Odyssey", "title from a tagged name");
        check(nsp::titleFromFileName("Super_Mario_Odyssey_0100000000010000_v0.nsp") == "Super Mario Odyssey", "title from an underscored name");
        check(nsp::titleFromFileName("Celeste - [01002B30028F6000].nsp") == "Celeste", "title without trailing separators");
        check(nsp::titleFromFileName("[0100000000010000][v0].nsp").empty(), "no title when only tags are left");
        check(nsp::titleFromFileName("mario odyssey final.nsp").empty(), "no title without an id");
    }

    std::string truncated = data.substr(0, data.size() - 10);
    util::writeFileAtomic(path, truncated);
    check(!nsp::readEntries(path, entries, error), "rejects a cut off package");
    util::writeFileAtomic(path, "PK\x03\x04 not a package at all");
    check(!nsp::readEntries(path, entries, error), "rejects other files");

    nsp::Meta meta;
    check(nsp::parseMeta(patchMeta(), meta, error), "parses a patch meta");
    check(meta.id == 0x0100ABCD00000800ull && meta.version == 0x30000 && meta.type == nsp::MetaPatch, "meta key");
    check(meta.contents.size() == 2, "leaves out delta fragments");
    if (meta.contents.size() == 2) {
        check(meta.contents[0].size == 0x123456789ull && meta.contents[0].type == nsp::ContentProgram, "content size and type");
        check(meta.contents[1].type == nsp::ContentControl && meta.contents[1].id[0] == 0x30, "keeps the contents after a delta");
        check(meta.contents[0].hash[0] == 0xA0, "content hash");
    }
    check(nsp::applicationId(meta) == 0x0100ABCD00000000ull, "application id of a patch");
    nsp::Meta dataPatch;
    dataPatch.type = nsp::MetaDataPatch;
    dataPatch.id = 0x0100ABCD0000F000ull;
    dataPatch.extendedHeader.assign(16, 0);
    dataPatch.extendedHeader[8 + 6] = 0x22;
    dataPatch.extendedHeader[8 + 7] = 0x01;
    check(nsp::applicationId(dataPatch) == 0x0122000000000000ull, "application id of a data patch comes from its header");
    check(nsp::applicationId(nsp::MetaAddOnContent, 0x0100ABCD00001005ull) == 0x0100ABCD00000000ull, "application id of an add-on");
    check(nsp::requiredSystemVersion(meta) == 0x10000000u, "required system version");
    check(!nsp::parseMeta(patchMeta().substr(0, 0x60), meta, error), "rejects a truncated meta");

    nsp::parseMeta(patchMeta(), meta, error);
    uint8_t self[16];
    for (int i = 0; i < 16; i++) self[i] = uint8_t(0xC0 + i);
    std::string record = nsp::installRecord(meta, self, 0x4321, true);
    check(record.size() == 8 + 0x18 + 3 * nsp::kContentInfoSize, "record size");
    if (record.size() >= 8 + 0x18 + 3 * nsp::kContentInfoSize) {
        auto at = [&](size_t i) { return uint8_t(record[i]); };
        check(at(2) == 3 && at(3) == 0, "record counts the meta itself");
        check(at(8 + 8) == 0 && at(8 + 11) == 0, "required system version is cleared");
        check(at(8) == 0x00 && at(8 + 7) == 0x01, "extended header is kept");
        size_t selfAt = 8 + 0x18;
        check(at(selfAt) == 0xC0 && at(selfAt + 0x10) == 0x21 && at(selfAt + 0x11) == 0x43 && at(selfAt + 0x16) == nsp::ContentMeta,
              "meta content comes first");
        check(at(selfAt + nsp::kContentInfoSize) == 0x10 && at(selfAt + 2 * nsp::kContentInfoSize) == 0x30, "then the other contents");
    }
    std::string kept = nsp::installRecord(meta, self, 0x4321, false);
    check(uint8_t(kept[8 + 11]) == 0x10, "required system version is kept when asked");
    check(nsp::hexId(self) == "c0c1c2c3c4c5c6c7c8c9cacbcccdcecf", "content id text");

    printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
