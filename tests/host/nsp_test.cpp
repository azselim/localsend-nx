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
