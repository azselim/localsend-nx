// Checks the .nsp container and content meta parsing against packages built here.
//
//   make -f Makefile.host test

#include <mbedtls/aes.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "ncz.hpp"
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

// A game card partition table: like PFS0, with 0x40-byte entries that also carry a hash.
std::string hfs0(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string names;
    std::vector<uint32_t> nameAt;
    for (const auto& f : files) {
        nameAt.push_back(uint32_t(names.size()));
        names += f.first + '\0';
    }
    while (names.size() % 16) names += '\0';
    std::string out("HFS0", 4);
    put(out, 4, files.size(), 4);
    put(out, 8, names.size(), 4);
    put(out, 12, 0, 4);
    uint64_t offset = 0;
    for (size_t i = 0; i < files.size(); i++) {
        size_t e = 16 + i * 0x40;
        put(out, e, offset, 8);
        put(out, e + 8, files[i].second.size(), 8);
        put(out, e + 16, nameAt[i], 4);
        put(out, e + 0x3F, 0, 1);
        offset += files[i].second.size();
    }
    out += names;
    for (const auto& f : files) out += f.second;
    return out;
}

// A game card image: its header, then the root partition table at 0xF000. Full dumps start with a key area.
std::string xci(const std::vector<std::pair<std::string, std::string>>& secure, bool keyArea) {
    size_t base = keyArea ? 0x1000 : 0;
    std::string out(base + 0xF000, '\0');
    memcpy(&out[base + 0x100], "HEAD", 4);
    put(out, base + 0x130, 0xF000, 8);
    out += hfs0({{"update", hfs0({{"0badf00d0badf00d0badf00d0badf00d.nca", std::string(70000, 'u')}})},
                 {"normal", hfs0({{"normal.bin", std::string(100, 'n')}})},
                 {"secure", hfs0(secure)}});
    return out;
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

// A Zstandard frame made of stored and repeated-byte blocks, which needs no compressor.
std::string zstdFrame(const std::string& data) {
    std::string out("\x28\xB5\x2F\xFD\xE0", 5);  // magic; single segment with an 8-byte content size
    put(out, out.size(), data.size(), 8);
    for (size_t at = 0; at < data.size();) {
        size_t n = std::min<size_t>(0x8000, data.size() - at);
        bool last = at + n == data.size();
        bool same = data.find_first_not_of(data[at], at) >= at + n;
        put(out, out.size(), uint32_t(last) | (same ? 2u : 0u) | uint32_t(n << 3), 3);
        out += same ? data.substr(at, 1) : data.substr(at, n);
        at += n;
    }
    return out;
}

struct NczSection {
    uint64_t offset, size, crypto;
};

// An NCA whose sections are encrypted with AES-CTR, and the same NCA as an .ncz in either layout.
void makeNcz(const std::vector<NczSection>& sections, uint8_t blockExponent, std::string& nca, std::string& ncz) {
    uint64_t end = sections.back().offset + sections.back().size;
    std::string plain(size_t(end), '\0');
    uint32_t seed = 1;
    for (size_t at = 0; at < plain.size(); at += 0x1000) {
        bool noise = (at / 0x1000) % 3 == 1 || at + 0x1000 >= plain.size();
        for (size_t i = at; i < std::min(plain.size(), at + 0x1000); i++) {
            seed = seed * 1103515245u + 12345u;
            plain[i] = noise ? char(seed >> 16) : char(at / 0x1000);
        }
    }
    nca = plain;
    ncz = plain.substr(0, 0x4000) + "NCZSECTN";
    put(ncz, ncz.size(), sections.size(), 8);
    for (size_t i = 0; i < sections.size(); i++) {
        const NczSection& s = sections[i];
        unsigned char key[16], counter[16] = {}, stream[16];
        for (int b = 0; b < 16; b++) key[b] = uint8_t(i * 16 + b);
        for (int b = 0; b < 8; b++) counter[b] = uint8_t(0x80 + i * 8 + b);
        put(ncz, ncz.size(), s.offset, 8);
        put(ncz, ncz.size(), s.size, 8);
        put(ncz, ncz.size(), s.crypto, 8);
        put(ncz, ncz.size(), 0, 8);
        ncz.append(reinterpret_cast<char*>(key), 16);
        ncz.append(reinterpret_cast<char*>(counter), 16);
        uint64_t from = std::max<uint64_t>(s.offset, 0x4000);
        if (s.crypto != 3 || from >= s.offset + s.size) continue;
        for (int b = 0; b < 8; b++) counter[15 - b] = uint8_t((from >> 4) >> (8 * b));
        mbedtls_aes_context aes;
        mbedtls_aes_init(&aes);
        mbedtls_aes_setkey_enc(&aes, key, 128);
        size_t off = 0;
        auto* p = reinterpret_cast<unsigned char*>(&nca[size_t(from)]);
        mbedtls_aes_crypt_ctr(&aes, size_t(s.offset + s.size - from), &off, counter, stream, p, p);
        mbedtls_aes_free(&aes);
    }
    std::string body = plain.substr(0x4000);
    if (!blockExponent) {
        ncz += zstdFrame(body);
        return;
    }
    size_t blockSize = size_t(1) << blockExponent, count = (body.size() + blockSize - 1) / blockSize;
    std::vector<std::string> blocks;
    for (size_t b = 0; b < count; b++) {
        std::string raw = body.substr(b * blockSize, blockSize);
        std::string packed = zstdFrame(raw);
        blocks.push_back(packed.size() < raw.size() ? packed : raw);
    }
    ncz += std::string("NCZBLOCK\x02\x01\x00", 11) + char(blockExponent);
    put(ncz, ncz.size(), count, 4);
    put(ncz, ncz.size(), body.size(), 8);
    for (const auto& b : blocks) put(ncz, ncz.size(), b.size(), 4);
    for (const auto& b : blocks) ncz += b;
}

bool decodeNcz(const std::string& ncz, size_t piece, std::string& out, std::string& error) {
    out.clear();
    bool ordered = true;
    nsp::NczDecoder decoder({[&](uint64_t size) { return out.empty(); },
                             [&](uint64_t at, const char* data, size_t size) {
                                 ordered = ordered && at == out.size();
                                 out.append(data, size);
                                 return true;
                             }});
    for (size_t at = 0; at < ncz.size(); at += piece) {
        if (!decoder.write(ncz.data() + at, std::min(piece, ncz.size() - at))) break;
    }
    bool ok = decoder.finish() && ordered;
    error = decoder.error();
    return ok;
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
        const std::vector<std::pair<std::string, std::string>> secure = {
            {"0123456789abcdef0123456789abcdef.cnmt.nca", std::string(700, 'm')},
            {"00112233445566778899aabbccddeeff.nca", std::string(9000, 'p')}};
        bool read = true, streamed = true;
        for (bool keyArea : {false, true}) {
            std::string image = xci(secure, keyArea);
            std::string xciPath = util::joinPath(dir, "sample.xci");
            util::writeFileAtomic(xciPath, image);
            read = read && nsp::readEntries(xciPath, entries, error) && entries.size() == 2 && entries[0].gamecard &&
                   entries[1].name == secure[1].first && image.compare(size_t(entries[1].offset), 9000, secure[1].second) == 0;
            for (size_t piece : {size_t(1), size_t(999), size_t(65536)}) {
                std::vector<std::pair<std::string, std::string>> files;
                bool complete = false;
                streamed = streamed && stream(image, piece, files, complete) && complete && files.size() == 2 &&
                           files[0].first == secure[0].first + " (end)" && files[1].second == secure[1].second;
            }
        }
        check(read, "reads the secure partition of game card images, with or without a key area");
        check(streamed, "streams game card images, passing over the update partition");
        std::string image = xci(secure, false);
        std::vector<std::pair<std::string, std::string>> files;
        bool complete = true;
        check(stream(image.substr(0, image.size() - 100), 4096, files, complete, image.size()) && !complete,
              "a cut off game card image isn't complete");
        std::string noSecure = image;
        size_t secureName = noSecure.find("secure");
        noSecure[secureName] = 'x';
        check(!stream(noSecure, 4096, files, complete), "rejects game card images without a secure partition");
    }

    {
        // A game card NCA's header, encrypted the way NCA headers are: AES-XTS per 0x200 sector, big-endian tweak.
        uint8_t key[32];
        for (int i = 0; i < 32; i++) key[i] = uint8_t(i * 7 + 3);
        std::string plain(nsp::kNcaHeadSize, '\0');
        for (size_t i = 0; i < plain.size(); i++) plain[i] = char(i * 13);
        memcpy(&plain[0x200], "NCA3", 4);
        plain[0x204] = 1;
        auto crypt = [&](const std::string& in, int mode) {
            std::string out(in.size(), '\0');
            mbedtls_aes_xts_context xts;
            mbedtls_aes_xts_init(&xts);
            if (mode == MBEDTLS_AES_ENCRYPT) mbedtls_aes_xts_setkey_enc(&xts, key, 256);
            else mbedtls_aes_xts_setkey_dec(&xts, key, 256);
            for (size_t sector = 0; sector < in.size() / 0x200; sector++) {
                unsigned char tweak[16] = {};
                tweak[15] = uint8_t(sector);
                mbedtls_aes_crypt_xts(&xts, mode, 0x200, tweak, reinterpret_cast<const unsigned char*>(in.data() + sector * 0x200),
                                      reinterpret_cast<unsigned char*>(&out[sector * 0x200]));
            }
            mbedtls_aes_xts_free(&xts);
            return out;
        };
        std::string head = crypt(plain, MBEDTLS_AES_ENCRYPT);
        check(nsp::markDownloaded(head.data(), key), "marks a game card NCA");
        std::string after = crypt(head, MBEDTLS_AES_DECRYPT);
        plain[0x204] = 0;
        check(after == plain, "only the distribution type changes");
        check(!nsp::markDownloaded(head.data(), key), "leaves downloaded NCAs alone");
        std::string other = crypt(std::string(nsp::kNcaHeadSize, 'x'), MBEDTLS_AES_ENCRYPT);
        check(!nsp::markDownloaded(other.data(), key), "leaves data that isn't an NCA header alone");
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
        check(nsp::isPackageName("a.NSP") && nsp::isPackageName("a.nsz") && nsp::isPackageName("a.Xci") && !nsp::isPackageName("a.xcz") && !nsp::isPackageName("nsp"), "recognizes package names");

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


    {
        // The first section starting inside the NCA header, as in small NCAs, and plain data before the first one.
        const std::vector<std::vector<NczSection>> layouts = {
            {{0xC00, 0x9400, 3}, {0xA000, 0x3000, 1}, {0xD000, 0x2A230, 3}},
            {{0x6000, 0x21000, 3}},
        };
        bool all = true;
        for (const auto& layout : layouts) {
            for (uint8_t exponent : {uint8_t(0), uint8_t(14)}) {
                std::string nca, ncz, out;
                makeNcz(layout, exponent, nca, ncz);
                for (size_t piece : {size_t(1) << 20, size_t(7), size_t(4093)}) {
                    if (!decodeNcz(ncz, piece, out, error) || out != nca) {
                        all = false;
                        printf("      layout at 0x%llx, exponent %u, pieces of %zu: %s\n", (unsigned long long)layout[0].offset,
                               exponent, piece, error.c_str());
                    }
                }
            }
        }
        check(all, "decompresses NCZ in both layouts, whatever the piece size");
        std::string nca, ncz, out;
        makeNcz(layouts[0], 14, nca, ncz);
        check(!decodeNcz(ncz.substr(0, ncz.size() - 50), 4096, out, error) && !error.empty(), "a cut off NCZ fails");
        ncz[0x4000] = 'X';
        check(!decodeNcz(ncz, 4096, out, error), "rejects data that isn't NCZ");
    }

    printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
