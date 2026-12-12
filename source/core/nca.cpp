#include <mbedtls/aes.h>

#include <cstring>

#include "nsp.hpp"

namespace nsp {

bool markDownloaded(char head[kNcaHeadSize], const uint8_t headerKey[32]) {
    // NCA headers are AES-XTS encrypted in 0x200-byte sectors, with the sector number as a big-endian tweak.
    // Sector 1 starts with the magic, then the distribution type: 0 for downloaded content, 1 for game cards.
    constexpr size_t kSector = 0x200;
    unsigned char tweak[16] = {};
    tweak[15] = 1;
    unsigned char sector[kSector];
    auto* encrypted = reinterpret_cast<unsigned char*>(head + kSector);
    mbedtls_aes_xts_context xts;
    mbedtls_aes_xts_init(&xts);
    bool changed = false;
    if (mbedtls_aes_xts_setkey_dec(&xts, headerKey, 256) == 0 &&
        mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_DECRYPT, kSector, tweak, encrypted, sector) == 0 &&
        memcmp(sector, "NCA3", 4) == 0 && sector[4] == 1) {
        sector[4] = 0;
        changed = mbedtls_aes_xts_setkey_enc(&xts, headerKey, 256) == 0 &&
                  mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_ENCRYPT, kSector, tweak, sector, encrypted) == 0;
    }
    mbedtls_aes_xts_free(&xts);
    return changed;
}

}  // namespace nsp
