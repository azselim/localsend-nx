#pragma once

/* Sockets and timing are handled by the application. */
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C

/* No persistent PSA key storage. */
#undef MBEDTLS_PSA_ITS_FILE_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C

/* TLS 1.3 in Mbed TLS goes through PSA, which is not thread safe without
 * MBEDTLS_THREADING_C. LocalSend peers accept TLS 1.2. */
#undef MBEDTLS_SSL_PROTO_TLS1_3
#undef MBEDTLS_SSL_TLS1_3_COMPATIBILITY_MODE
#undef MBEDTLS_SSL_EARLY_DATA
#undef MBEDTLS_SSL_RECORD_SIZE_LIMIT

/* Randomness comes from mbedtls_hardware_poll() in platform code. */
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT

#if defined(__SWITCH__)
#define MBEDTLS_SHA256_USE_ARMV8_A_CRYPTO_ONLY
#define MBEDTLS_AES_USE_HARDWARE_ONLY
/* mbedtls_ms_time() is provided by platform code. */
#define MBEDTLS_PLATFORM_MS_TIME_ALT
#endif
