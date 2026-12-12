#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace nsp {

// Turns an .ncz, the compressed NCA inside an .nsz, back into the NCA as it arrives.
// The format comes from nsz (https://github.com/nicoboss/nsz, MIT): the NCA header as is, a table of the
// NCA's sections with their keys, then the decrypted sections compressed with Zstandard, either as one
// stream or in independently compressed blocks. Sections are encrypted again with AES-CTR on the way out.
class NczDecoder {
public:
    struct Handler {
        // The size of the NCA, once it's known and before any data.
        std::function<bool(uint64_t size)> start;
        // The NCA in order, from offset 0.
        std::function<bool(uint64_t at, const char* data, size_t size)> data;
    };
    explicit NczDecoder(Handler handler);
    ~NczDecoder();
    NczDecoder(const NczDecoder&) = delete;
    NczDecoder& operator=(const NczDecoder&) = delete;

    // False once the data turned out malformed or a handler returned false.
    bool write(const char* data, size_t size);
    // The whole NCA came out.
    bool finish();
    // Why write() or finish() failed, unless a handler made it fail.
    const std::string& error() const { return error_; }

private:
    struct State;
    std::unique_ptr<State> s_;
    std::string error_;
};

}  // namespace nsp
