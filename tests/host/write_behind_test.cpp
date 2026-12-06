// Checks that WriteBehind writes everything in order and reports failures.

#include <cstdio>
#include <cstring>
#include <string>

#include "platform.hpp"
#include "write_behind.hpp"

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failures++;
}

// Writes `total` bytes of a counting pattern in pieces of up to `chunk`.
bool feed(ls::WriteBehind& w, size_t total) {
    size_t at = 0;
    while (at < total) {
        char* buf = w.buffer();
        if (!buf) return false;
        size_t n = std::min(w.chunkSize(), total - at);
        for (size_t i = 0; i < n; i++) buf[i] = char((at + i) % 251);
        w.commit(n);
        at += n;
    }
    return true;
}

bool pattern(const std::string& s) {
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != char(i % 251)) return false;
    }
    return true;
}

} // namespace

int main() {
    {
        ls::BufferBudget budget(1 << 20);
        std::string out;
        int calls = 0;
        ls::WriteBehind w([&](const char* d, size_t n) {
            if (++calls % 7 == 0) plat::sleepMs(2);
            out.append(d, n);
            return true;
        }, 4096, 64 * 1024, budget);
        check(feed(w, 1000000), "accepts all data");
        check(w.finish(), "finishes");
        check(out.size() == 1000000 && pattern(out), "writes everything in order");
    }
    {
        ls::BufferBudget budget(1 << 20);
        size_t written = 0;
        ls::WriteBehind w([&](const char*, size_t n) {
            written += n;
            return written < 50000;
        }, 4096, 32 * 1024, budget);
        bool fed = feed(w, 1000000);
        check(!fed || !w.finish(), "reports a failed write");
        check(written < 100000, "stops writing after a failure");
    }
    {
        ls::BufferBudget budget(1 << 20);
        size_t written = 0;
        ls::WriteBehind w([&](const char*, size_t n) {
            plat::sleepMs(5);
            written += n;
            return true;
        }, 4096, 64 * 1024, budget);
        feed(w, 64 * 1024);
        w.abort();
        check(written < 64 * 1024, "abort drops queued data");
        check(w.buffer() == nullptr, "no buffers after abort");
    }
    {
        ls::BufferBudget budget(16 * 1024);
        std::string a, b;
        ls::WriteBehind wa([&](const char* d, size_t n) { a.append(d, n); return true; }, 4096, 1 << 20, budget);
        ls::WriteBehind wb([&](const char* d, size_t n) { b.append(d, n); return true; }, 4096, 1 << 20, budget);
        check(feed(wa, 300000) && feed(wb, 300000) && wa.finish() && wb.finish(), "shares a small budget");
        check(pattern(a) && pattern(b) && a.size() == 300000 && b.size() == 300000, "both writers complete");
    }
    printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
