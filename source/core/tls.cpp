#include "tls.hpp"

#include <cstring>
#include <mutex>

#include <mbedtls/ecp.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform_time.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include "platform.hpp"
#include "util.hpp"

extern "C" int mbedtls_hardware_poll(void*, unsigned char* output, size_t len, size_t* olen) {
    plat::randomBytes(output, len);
    *olen = len;
    return 0;
}

#if defined(__SWITCH__)
extern "C" mbedtls_ms_time_t mbedtls_ms_time(void) {
    return mbedtls_ms_time_t(plat::nowMs());
}
#endif

namespace tls {

namespace {

mbedtls_x509_crt g_cert;
mbedtls_pk_context g_key;
mbedtls_ssl_config g_conf;
mbedtls_ssl_config g_srvConf;
mbedtls_x509_crt g_roots;
mbedtls_ssl_config g_webConf;
bool g_webReady = false;
std::mutex g_webMutex;
std::string g_fingerprint;
bool g_ready = false;

int rng(void*, unsigned char* out, size_t len) {
    plat::randomBytes(out, len);
    return 0;
}

std::string errorText(int code) {
    char buf[160];
    mbedtls_strerror(code, buf, sizeof(buf));
    return util::format("%s (-0x%04x)", buf, unsigned(-code));
}

std::string toHex(const unsigned char* data, size_t len, bool upper) {
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; i++) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 15]);
    }
    return out;
}

bool generateIdentity(const std::string& certPath, const std::string& keyPath, std::string* error) {
    mbedtls_pk_context key;
    mbedtls_x509write_cert crt;
    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&crt);

    bool ok = false;
    int r;
    std::vector<unsigned char> certPem(4096), keyPem(2048);
    unsigned char serial[16];
    rng(nullptr, serial, sizeof(serial));
    serial[0] = uint8_t((serial[0] & 0x7F) | 0x01);

    if ((r = mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY))) != 0 ||
        (r = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(key), rng, nullptr)) != 0) {
        if (error) *error = "key generation failed: " + errorText(r);
        goto done;
    }

    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&crt, &key);
    mbedtls_x509write_crt_set_issuer_key(&crt, &key);
    if ((r = mbedtls_x509write_crt_set_subject_name(&crt, "CN=LocalSend User")) != 0 ||
        (r = mbedtls_x509write_crt_set_issuer_name(&crt, "CN=LocalSend User")) != 0 ||
        (r = mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial))) != 0 ||
        (r = mbedtls_x509write_crt_set_validity(&crt, "20200101000000", "20491231235959")) != 0 ||
        (r = mbedtls_x509write_crt_pem(&crt, certPem.data(), certPem.size(), rng, nullptr)) != 0 ||
        (r = mbedtls_pk_write_key_pem(&key, keyPem.data(), keyPem.size())) != 0) {
        if (error) *error = "certificate creation failed: " + errorText(r);
        goto done;
    }

    if (!util::writeFileAtomic(keyPath, reinterpret_cast<const char*>(keyPem.data())) ||
        !util::writeFileAtomic(certPath, reinterpret_cast<const char*>(certPem.data()))) {
        if (error) *error = "could not write certificate to " + certPath;
        goto done;
    }
    ok = true;

done:
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&key);
    return ok;
}

bool loadIdentity(const std::string& certPath, const std::string& keyPath, std::string* error) {
    mbedtls_x509_crt_free(&g_cert);
    mbedtls_pk_free(&g_key);
    mbedtls_x509_crt_init(&g_cert);
    mbedtls_pk_init(&g_key);
    int r;
    if ((r = mbedtls_x509_crt_parse_file(&g_cert, certPath.c_str())) != 0 ||
        (r = mbedtls_pk_parse_keyfile(&g_key, keyPath.c_str(), nullptr, rng, nullptr)) != 0 ||
        (r = mbedtls_pk_check_pair(&g_cert.pk, &g_key, rng, nullptr)) != 0) {
        if (error) *error = "could not load certificate: " + errorText(r);
        return false;
    }
    return true;
}

class TlsStream : public net::Stream {
public:
    explicit TlsStream(int fd) : sock_(fd) { mbedtls_ssl_init(&ssl_); }
    ~TlsStream() override {
        close();
        mbedtls_ssl_free(&ssl_);
    }

    bool handshake(const mbedtls_ssl_config* conf, bool requirePeerCert, std::string& peerFingerprint, std::string* error,
                   const char* hostname = nullptr) {
        syncSocket();
        int r = mbedtls_ssl_setup(&ssl_, conf);
        if (r == 0 && hostname) r = mbedtls_ssl_set_hostname(&ssl_, hostname);
        if (r != 0) {
            if (error) *error = "TLS setup failed: " + errorText(r);
            return false;
        }
        mbedtls_ssl_set_bio(&ssl_, &sock_, bioSend, bioRecv, nullptr);
        while ((r = mbedtls_ssl_handshake(&ssl_)) != 0) {
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (error) *error = "TLS handshake failed: " + errorText(r);
            if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && error) {
                char why[256];
                mbedtls_x509_crt_verify_info(why, sizeof(why), "", mbedtls_ssl_get_verify_result(&ssl_));
                *error = "certificate not trusted: " + util::trim(why);
            }
            return false;
        }
        const mbedtls_x509_crt* peer = mbedtls_ssl_get_peer_cert(&ssl_);
        if (!peer && requirePeerCert) {
            if (error) *error = "server sent no certificate";
            return false;
        }
        if (peer) peerFingerprint = sha256Hex(peer->raw.p, peer->raw.len, true);
        open_ = true;
        return true;
    }

    long read(void* buf, size_t len) override {
        syncSocket();
        while (true) {
            int r = mbedtls_ssl_read(&ssl_, static_cast<unsigned char*>(buf), len);
            if (r >= 0) return r;
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
            return -1;
        }
    }

    bool writeAll(const void* buf, size_t len) override {
        syncSocket();
        const unsigned char* p = static_cast<const unsigned char*>(buf);
        while (len > 0) {
            int r = mbedtls_ssl_write(&ssl_, p, len);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0) return false;
            p += r;
            len -= size_t(r);
        }
        return true;
    }

    void close() override {
        if (open_) {
            sock_.setTimeout(1000);
            mbedtls_ssl_close_notify(&ssl_);
            open_ = false;
        }
        sock_.close();
    }

    int fd() const override { return sock_.fd(); }

private:
    void syncSocket() {
        sock_.setTimeout(timeoutMs_);
        sock_.setCancel(cancel_);
    }

    static int bioSend(void* ctx, const unsigned char* buf, size_t len) {
        long n = static_cast<net::SocketStream*>(ctx)->writeSome(buf, len);
        return n < 0 ? MBEDTLS_ERR_NET_SEND_FAILED : int(n);
    }

    static int bioRecv(void* ctx, unsigned char* buf, size_t len) {
        long n = static_cast<net::SocketStream*>(ctx)->read(buf, len);
        return n < 0 ? MBEDTLS_ERR_NET_RECV_FAILED : int(n);
    }

    net::SocketStream sock_;
    mbedtls_ssl_context ssl_;
    bool open_ = false;
};

} // namespace

bool initIdentity(const std::string& dir, std::string* error) {
    if (g_ready) return true;
    psa_crypto_init();
    mbedtls_x509_crt_init(&g_cert);
    mbedtls_pk_init(&g_key);

    util::makeDirs(dir);
    std::string certPath = util::joinPath(dir, "cert.pem");
    std::string keyPath = util::joinPath(dir, "key.pem");

    std::string loadError;
    if (!util::fileExists(certPath) || !util::fileExists(keyPath) || !loadIdentity(certPath, keyPath, &loadError)) {
        if (!generateIdentity(certPath, keyPath, error)) return false;
        if (!loadIdentity(certPath, keyPath, error)) return false;
    }

    g_fingerprint = sha256Hex(g_cert.raw.p, g_cert.raw.len, true);

    mbedtls_ssl_config_init(&g_conf);
    int r = mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (r != 0) {
        if (error) *error = "TLS config failed: " + errorText(r);
        return false;
    }
    mbedtls_ssl_conf_authmode(&g_conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&g_conf, rng, nullptr);
    if ((r = mbedtls_ssl_conf_own_cert(&g_conf, &g_cert, &g_key)) != 0) {
        if (error) *error = "TLS certificate setup failed: " + errorText(r);
        return false;
    }

    // Server side for the encrypted (HTTPS) mode. Senders are identified by the info they send, not a client certificate.
    mbedtls_ssl_config_init(&g_srvConf);
    if ((r = mbedtls_ssl_config_defaults(&g_srvConf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                         MBEDTLS_SSL_PRESET_DEFAULT)) != 0 ||
        (r = mbedtls_ssl_conf_own_cert(&g_srvConf, &g_cert, &g_key)) != 0) {
        if (error) *error = "TLS server setup failed: " + errorText(r);
        return false;
    }
    mbedtls_ssl_conf_authmode(&g_srvConf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&g_srvConf, rng, nullptr);
    g_ready = true;
    return true;
}

const std::string& fingerprint() {
    return g_fingerprint;
}

std::unique_ptr<net::Stream> connectClient(int fd, int timeoutMs, const std::atomic<bool>* cancel,
                                           std::string& peerFingerprint, std::string* error) {
    if (!g_ready) {
        net::closeFd(fd);
        if (error) *error = "TLS is not initialized";
        return nullptr;
    }
    auto stream = std::make_unique<TlsStream>(fd);
    stream->setTimeout(timeoutMs);
    stream->setCancel(cancel);
    if (!stream->handshake(&g_conf, true, peerFingerprint, error)) return nullptr;
    return stream;
}

bool loadTrustedRoots(const std::string& pemPath, std::string* error) {
    std::lock_guard<std::mutex> lock(g_webMutex);
    if (g_webReady) return true;
    if (!g_ready) {
        if (error) *error = "TLS is not initialized";
        return false;
    }
    mbedtls_x509_crt_init(&g_roots);
    int r = mbedtls_x509_crt_parse_file(&g_roots, pemPath.c_str());
    // A positive result counts certificates that failed to parse, which is fine as long as most loaded.
    if (r < 0 || !g_roots.raw.p) {
        mbedtls_x509_crt_free(&g_roots);
        if (error) *error = "could not load " + pemPath + ": " + errorText(r);
        return false;
    }
    mbedtls_ssl_config_init(&g_webConf);
    if ((r = mbedtls_ssl_config_defaults(&g_webConf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                         MBEDTLS_SSL_PRESET_DEFAULT)) != 0) {
        if (error) *error = "TLS config failed: " + errorText(r);
        return false;
    }
    mbedtls_ssl_conf_authmode(&g_webConf, MBEDTLS_SSL_VERIFY_REQUIRED);
    // Consoles that don't sync the time often have a clock that is behind, which would make every
    // recently issued certificate look not yet valid.
    mbedtls_ssl_conf_verify(&g_webConf, [](void*, mbedtls_x509_crt*, int, uint32_t* flags) {
        *flags &= ~uint32_t(MBEDTLS_X509_BADCERT_FUTURE);
        return 0;
    }, nullptr);
    mbedtls_ssl_conf_ca_chain(&g_webConf, &g_roots, nullptr);
    mbedtls_ssl_conf_rng(&g_webConf, rng, nullptr);
    g_webReady = true;
    return true;
}

std::unique_ptr<net::Stream> connectVerified(int fd, const std::string& host, int timeoutMs, const std::atomic<bool>* cancel,
                                             std::string* error) {
    if (!g_webReady) {
        net::closeFd(fd);
        if (error) *error = "trusted certificates are not loaded";
        return nullptr;
    }
    auto stream = std::make_unique<TlsStream>(fd);
    stream->setTimeout(timeoutMs);
    stream->setCancel(cancel);
    std::string peer;
    if (!stream->handshake(&g_webConf, true, peer, error, host.c_str())) return nullptr;
    return stream;
}

std::unique_ptr<net::Stream> acceptServer(int fd, int timeoutMs, const std::atomic<bool>* cancel, std::string* error) {
    if (!g_ready) {
        net::closeFd(fd);
        if (error) *error = "TLS is not initialized";
        return nullptr;
    }
    auto stream = std::make_unique<TlsStream>(fd);
    stream->setTimeout(timeoutMs);
    stream->setCancel(cancel);
    std::string peer;
    if (!stream->handshake(&g_srvConf, false, peer, error)) return nullptr;
    return stream;
}

Sha256::Sha256() {
    auto* ctx = new mbedtls_sha256_context;
    mbedtls_sha256_init(ctx);
    mbedtls_sha256_starts(ctx, 0);
    ctx_ = ctx;
}

Sha256::~Sha256() {
    auto* ctx = static_cast<mbedtls_sha256_context*>(ctx_);
    mbedtls_sha256_free(ctx);
    delete ctx;
}

void Sha256::update(const void* data, size_t len) {
    mbedtls_sha256_update(static_cast<mbedtls_sha256_context*>(ctx_), static_cast<const unsigned char*>(data), len);
}

std::string Sha256::finishHex(bool upper) {
    unsigned char out[32];
    mbedtls_sha256_finish(static_cast<mbedtls_sha256_context*>(ctx_), out);
    return toHex(out, sizeof(out), upper);
}

std::string sha256Hex(const void* data, size_t len, bool upper) {
    unsigned char out[32];
    mbedtls_sha256(static_cast<const unsigned char*>(data), len, out, 0);
    return toHex(out, sizeof(out), upper);
}

} // namespace tls
