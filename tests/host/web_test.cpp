// Checks the helpers behind the browser page: icons as base64, the trust cookie and browser names.
//
//   make -f Makefile.host test

#include <cstdio>
#include <string>

#include "settings.hpp"
#include "util.hpp"

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failures++;
}

} // namespace

int main() {
    check(util::base64("") == "", "base64 of nothing");
    check(util::base64("f") == "Zg==", "base64 pads one byte");
    check(util::base64("fo") == "Zm8=", "base64 pads two bytes");
    check(util::base64("foobar") == "Zm9vYmFy", "base64 of whole groups");
    check(util::base64(std::string("\xff\xfe\x00", 3)) == "//4A", "base64 of binary data");

    std::string header = "theme=dark; lsnx_trust=abc123;other=1";
    check(util::cookie(header, "lsnx_trust") == "abc123", "finds a cookie among others");
    check(util::cookie(header, "other") == "1", "finds the last cookie");
    check(util::cookie(header, "lsnx").empty(), "doesn't match part of a name");
    check(util::cookie("xlsnx_trust=1", "lsnx_trust").empty(), "doesn't match the end of a name");
    check(util::cookie("", "lsnx_trust").empty(), "no cookies");

    check(util::browserName("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 "
                            "Safari/537.36") == "Chrome on Mac",
          "Chrome on Mac");
    check(util::browserName("Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) "
                            "Version/18.0 Mobile/15E148 Safari/604.1") == "Safari on iPhone",
          "Safari on iPhone, not Mac");
    check(util::browserName("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 "
                            "Safari/537.36 Edg/131.0.0.0") == "Edge on Windows",
          "Edge, which also says Chrome");
    check(util::browserName("Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 "
                            "Mobile Safari/537.36") == "Chrome on Android",
          "Chrome on Android, not Linux");
    check(util::browserName("Mozilla/5.0 (X11; Linux x86_64; rv:133.0) Gecko/20100101 Firefox/133.0") == "Firefox on Linux",
          "Firefox on Linux");
    check(util::browserName("") == "Browser", "unknown browser");

    std::string path = "build-host/web-data/settings.json";
    ls::Settings s;
    s.alias = "Test";
    ls::TrustedBrowser b;
    b.hash = std::string(64, 'a');
    b.name = "Chrome on Mac";
    b.added = 1797378456;
    b.lastUsed = 1797465000;
    s.trustedBrowsers.push_back(b);
    b.hash = "short";
    s.trustedBrowsers.push_back(b);
    check(s.save(path), "saves settings");
    ls::Settings loaded;
    check(loaded.load(path), "loads settings");
    check(loaded.trustedBrowsers.size() == 1, "keeps trusted browsers, skipping malformed ones");
    if (!loaded.trustedBrowsers.empty()) {
        const ls::TrustedBrowser& t = loaded.trustedBrowsers[0];
        check(t.hash == std::string(64, 'a') && t.name == "Chrome on Mac" && t.added == 1797378456 && t.lastUsed == 1797465000,
              "trusted browser details");
    }

    printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
