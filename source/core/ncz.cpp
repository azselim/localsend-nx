#include "ncz.hpp"

#include <mbedtls/aes.h>
#include <zstd.h>
#include <zstd_errors.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace nsp {
namespace {

constexpr uint64_t kHeader = 0x4000;  // the NCA header, stored as is
constexpr size_t kSectionSize = 0x40;
constexpr uint64_t kMaxSections = 1024;
constexpr uint32_t kMaxBlocks = 1u << 22;
constexpr uint8_t kMinBlockExponent = 14, kMaxBlockExponent = 24;
constexpr size_t kChunk = 256 * 1024;

uint32_t read32(const char* p) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; i--) v = (v << 8) | uint8_t(p[i]);
    return v;
}

uint64_t read64(const char* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | uint8_t(p[i]);
    return v;
}

struct Section {
    uint64_t offset = 0, size = 0, crypto = 0;
    uint8_t key[16] = {}, counter[16] = {};
    uint64_t end() const { return offset + size; }
    bool encrypted() const { return crypto == 3 || crypto == 4; }  // AES-CTR, and AES-CTR for patches (BKTR)
};

std::string zstdError(size_t rc) {
    ZSTD_ErrorCode code = ZSTD_getErrorCode(rc);
    if (code == ZSTD_error_memory_allocation || code == ZSTD_error_frameParameter_windowTooLarge) {
        return "The package was compressed with settings that need more memory than the Switch has free";
    }
    return std::string("The compressed content is damaged (") + ZSTD_getErrorName(rc) + ")";
}

}  // namespace

struct NczDecoder::State {
    Handler handler;
    enum class Stage { Head, Body, Done, Failed } stage = Stage::Head;
    std::string head;  // everything before the compressed data
    std::vector<Section> sections;
    uint64_t ncaSize = 0;
    uint64_t pos = 0;  // where the next byte goes in the NCA
    size_t section = 0;

    mbedtls_aes_context aes;
    bool aesReady = false;
    unsigned char nonce[16] = {}, stream[16] = {};
    size_t streamOffset = 0;
    std::vector<unsigned char> encrypted;

    ZSTD_DStream* zstream = nullptr;
    bool frameEnded = false;
    std::vector<char> out;

    bool blocks = false;
    uint64_t blockSize = 0, blockTotal = 0;
    std::vector<uint32_t> blockSizes;
    size_t block = 0;
    std::string pending;  // the part of the current block that has arrived
    ZSTD_DCtx* dctx = nullptr;

    State() { mbedtls_aes_init(&aes); }
    ~State() {
        mbedtls_aes_free(&aes);
        if (zstream) ZSTD_freeDStream(zstream);
        if (dctx) ZSTD_freeDCtx(dctx);
    }
};

NczDecoder::NczDecoder(Handler handler) : s_(std::make_unique<State>()) { s_->handler = std::move(handler); }

NczDecoder::~NczDecoder() = default;

bool NczDecoder::write(const char* data, size_t size) {
    State& s = *s_;
    auto fail = [&](const std::string& message) {
        if (!message.empty() && error_.empty()) error_ = message;
        s.stage = State::Stage::Failed;
        return false;
    };

    // Sends decompressed bytes on as the NCA, encrypting the sections that were encrypted.
    auto emit = [&](const char* p, size_t n) {
        while (n > 0) {
            // Anything past the last section isn't part of the NCA.
            if (s.pos >= s.ncaSize) return true;
            while (s.pos >= s.sections[s.section].end()) {
                s.section++;
                s.aesReady = false;
            }
            const Section& sec = s.sections[s.section];
            size_t part = size_t(std::min<uint64_t>(n, sec.end() - s.pos));
            if (!sec.encrypted()) {
                if (!s.handler.data(s.pos, p, part)) return fail("");
            } else {
                if (!s.aesReady) {
                    if (mbedtls_aes_setkey_enc(&s.aes, sec.key, 128) != 0) return fail("Couldn't decrypt the compressed content");
                    // The counter is the section's nonce followed by the block number, big-endian.
                    memcpy(s.nonce, sec.counter, 8);
                    uint64_t blockNumber = s.pos >> 4;
                    for (int i = 0; i < 8; i++) s.nonce[15 - i] = uint8_t(blockNumber >> (i * 8));
                    s.streamOffset = 0;
                    if (s.pos & 15) {
                        mbedtls_aes_crypt_ecb(&s.aes, MBEDTLS_AES_ENCRYPT, s.nonce, s.stream);
                        for (int i = 15; i >= 0 && ++s.nonce[i] == 0; i--) {
                        }
                        s.streamOffset = size_t(s.pos & 15);
                    }
                    s.aesReady = true;
                }
                s.encrypted.resize(kChunk);
                for (size_t done = 0; done < part;) {
                    size_t k = std::min(kChunk, part - done);
                    mbedtls_aes_crypt_ctr(&s.aes, k, &s.streamOffset, s.nonce, s.stream,
                                          reinterpret_cast<const unsigned char*>(p + done), s.encrypted.data());
                    if (!s.handler.data(s.pos + done, reinterpret_cast<const char*>(s.encrypted.data()), k)) return fail("");
                    done += k;
                }
            }
            s.pos += part;
            p += part;
            n -= part;
        }
        return true;
    };

    auto decodeBlock = [&](const char* p, size_t n) {
        uint64_t expected = s.blockSize;
        if (s.block + 1 == s.blockSizes.size() && s.blockTotal % s.blockSize) expected = s.blockTotal % s.blockSize;
        // Blocks that didn't get smaller are stored as they are.
        if (n >= expected) return emit(p, size_t(expected));
        if (!s.dctx && !(s.dctx = ZSTD_createDCtx())) return fail("Not enough memory to decompress the package");
        s.out.resize(size_t(s.blockSize));
        size_t rc = ZSTD_decompressDCtx(s.dctx, s.out.data(), size_t(expected), p, n);
        if (ZSTD_isError(rc)) return fail(zstdError(rc));
        return emit(s.out.data(), rc);
    };

    auto body = [&](const char* p, size_t n) {
        if (s.blocks) {
            while (n > 0 && s.block < s.blockSizes.size()) {
                size_t want = s.blockSizes[s.block] - s.pending.size();
                size_t take = std::min(want, n);
                if (s.pending.empty() && take == want) {
                    if (!decodeBlock(p, take)) return false;
                } else {
                    s.pending.append(p, take);
                    if (s.pending.size() == s.blockSizes[s.block]) {
                        if (!decodeBlock(s.pending.data(), s.pending.size())) return false;
                        s.pending.clear();
                    }
                }
                if (s.pending.empty()) s.block++;
                p += take;
                n -= take;
            }
            return true;
        }
        ZSTD_inBuffer in{p, n, 0};
        s.out.resize(ZSTD_DStreamOutSize());
        for (;;) {
            ZSTD_outBuffer o{s.out.data(), s.out.size(), 0};
            size_t rc = ZSTD_decompressStream(s.zstream, &o, &in);
            if (ZSTD_isError(rc)) return fail(zstdError(rc));
            s.frameEnded = rc == 0;
            if (o.pos && !emit(s.out.data(), o.pos)) return false;
            if (in.pos == in.size && o.pos < o.size) return true;
        }
    };

    switch (s.stage) {
        case State::Stage::Failed: return false;
        case State::Stage::Done: return true;
        case State::Stage::Body: return body(data, size);
        case State::Stage::Head: break;
    }

    s.head.append(data, size);
    const std::string& h = s.head;
    size_t need = kHeader + 16;
    if (h.size() < need) return true;
    if (memcmp(h.data() + kHeader, "NCZSECTN", 8) != 0) return fail("This isn't a compressed NCA (NCZ)");
    uint64_t count = read64(h.data() + kHeader + 8);
    if (count == 0 || count > kMaxSections) return fail("The compressed content has an unexpected layout");
    need += size_t(count) * kSectionSize + 8;
    if (h.size() < need) return true;
    size_t at = kHeader + 16;
    s.sections.clear();
    for (uint64_t i = 0; i < count; i++, at += kSectionSize) {
        Section sec;
        sec.offset = read64(h.data() + at);
        sec.size = read64(h.data() + at + 8);
        sec.crypto = read64(h.data() + at + 16);
        memcpy(sec.key, h.data() + at + 32, 16);
        memcpy(sec.counter, h.data() + at + 48, 16);
        s.sections.push_back(sec);
    }
    size_t bodyStart = at;
    s.blocks = memcmp(h.data() + at, "NCZBLOCK", 8) == 0;
    if (s.blocks) {
        need = at + 24;
        if (h.size() < need) return true;
        uint8_t exponent = uint8_t(h[at + 11]);
        uint32_t blockCount = read32(h.data() + at + 12);
        if (exponent < kMinBlockExponent || exponent > kMaxBlockExponent || blockCount == 0 || blockCount > kMaxBlocks) {
            return fail("The compressed content has an unexpected layout");
        }
        need += size_t(blockCount) * 4;
        if (h.size() < need) return true;
        s.blockSize = uint64_t(1) << exponent;
        s.blockTotal = read64(h.data() + at + 16);
        s.blockSizes.resize(blockCount);
        for (uint32_t i = 0; i < blockCount; i++) {
            s.blockSizes[i] = read32(h.data() + at + 24 + size_t(i) * 4);
            if (s.blockSizes[i] == 0 || s.blockSizes[i] > s.blockSize) return fail("The compressed content has an unexpected layout");
        }
        bodyStart = need;
    } else {
        s.zstream = ZSTD_createDStream();
        if (!s.zstream || ZSTD_isError(ZSTD_initDStream(s.zstream))) return fail("Not enough memory to decompress the package");
    }

    // The data between the header and the first listed section isn't encrypted.
    if (s.sections[0].offset > kHeader) {
        Section gap;
        gap.offset = kHeader;
        gap.size = s.sections[0].offset - kHeader;
        gap.crypto = 1;
        s.sections.insert(s.sections.begin(), gap);
    }
    for (size_t i = 0; i < s.sections.size(); i++) {
        const Section& sec = s.sections[i];
        if (sec.size == 0 || sec.end() < sec.offset || (i > 0 && sec.offset != s.sections[i - 1].end())) {
            return fail("The compressed content has an unexpected layout");
        }
    }
    s.ncaSize = s.sections.back().end();
    if (s.ncaSize <= kHeader) return fail("The compressed content has an unexpected layout");

    std::string head = std::move(s.head);
    s.head = std::string();
    if (!s.handler.start(s.ncaSize) || !s.handler.data(0, head.data(), kHeader)) return fail("");
    s.pos = kHeader;
    s.section = 0;
    s.stage = State::Stage::Body;
    return head.size() == bodyStart || body(head.data() + bodyStart, head.size() - bodyStart);
}

bool NczDecoder::finish() {
    State& s = *s_;
    if (s.stage == State::Stage::Failed) return false;
    if (s.stage == State::Stage::Done) return true;
    if (s.stage != State::Stage::Body || s.pos != s.ncaSize || (!s.blocks && !s.frameEnded)) {
        if (error_.empty()) error_ = "The compressed content ended early";
        s.stage = State::Stage::Failed;
        return false;
    }
    s.stage = State::Stage::Done;
    return true;
}

}  // namespace nsp
