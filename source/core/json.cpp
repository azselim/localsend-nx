#include "json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace json {

static const Value kNull;
static const std::string kEmpty;

Value Value::array() {
    Value v;
    v.type_ = Type::Array;
    return v;
}

Value Value::object() {
    Value v;
    v.type_ = Type::Object;
    return v;
}

int64_t Value::asInt(int64_t fallback) const {
    if (type_ != Type::Number) return fallback;
    return isInt_ ? int_ : int64_t(num_);
}

const std::string& Value::asString() const {
    return type_ == Type::String ? str_ : kEmpty;
}

const Value& Value::operator[](const std::string& key) const {
    if (type_ != Type::Object) return kNull;
    for (const auto& kv : obj_) {
        if (kv.first == key) return kv.second;
    }
    return kNull;
}

bool Value::has(const std::string& key) const {
    if (type_ != Type::Object) return false;
    for (const auto& kv : obj_) {
        if (kv.first == key) return true;
    }
    return false;
}

Value& Value::set(const std::string& key, Value v) {
    if (type_ != Type::Object) {
        *this = object();
    }
    for (auto& kv : obj_) {
        if (kv.first == key) {
            kv.second = std::move(v);
            return kv.second;
        }
    }
    obj_.emplace_back(key, std::move(v));
    return obj_.back().second;
}

const Value& Value::at(size_t i) const {
    if (type_ != Type::Array || i >= arr_.size()) return kNull;
    return arr_[i];
}

void Value::push(Value v) {
    if (type_ != Type::Array) {
        *this = array();
    }
    arr_.push_back(std::move(v));
}

static void escapeString(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(char(c));
                }
        }
    }
    out.push_back('"');
}

void Value::dumpTo(std::string& out) const {
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += bool_ ? "true" : "false"; break;
        case Type::Number: {
            char buf[40];
            if (isInt_) {
                snprintf(buf, sizeof(buf), "%lld", (long long)int_);
            } else if (std::isfinite(num_)) {
                snprintf(buf, sizeof(buf), "%.17g", num_);
            } else {
                snprintf(buf, sizeof(buf), "null");
            }
            out += buf;
            break;
        }
        case Type::String: escapeString(str_, out); break;
        case Type::Array: {
            out.push_back('[');
            for (size_t i = 0; i < arr_.size(); i++) {
                if (i) out.push_back(',');
                arr_[i].dumpTo(out);
            }
            out.push_back(']');
            break;
        }
        case Type::Object: {
            out.push_back('{');
            for (size_t i = 0; i < obj_.size(); i++) {
                if (i) out.push_back(',');
                escapeString(obj_[i].first, out);
                out.push_back(':');
                obj_[i].second.dumpTo(out);
            }
            out.push_back('}');
            break;
        }
    }
}

std::string Value::dump() const {
    std::string out;
    dumpTo(out);
    return out;
}

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    bool parseDocument(Value& out, std::string* error) {
        skipWs();
        if (!parseValue(out, 0)) {
            if (error) *error = error_.empty() ? "invalid JSON" : error_;
            return false;
        }
        skipWs();
        if (pos_ != s_.size()) {
            if (error) *error = "trailing characters";
            return false;
        }
        return true;
    }

private:
    bool fail(const char* msg) {
        if (error_.empty()) error_ = msg;
        return false;
    }

    void skipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\n' || s_[pos_] == '\r' || s_[pos_] == '\t')) pos_++;
    }

    bool literal(const char* lit) {
        size_t i = 0;
        while (lit[i]) {
            if (pos_ + i >= s_.size() || s_[pos_ + i] != lit[i]) return false;
            i++;
        }
        pos_ += i;
        return true;
    }

    bool parseValue(Value& out, int depth) {
        if (depth > 64) return fail("nesting too deep");
        if (pos_ >= s_.size()) return fail("unexpected end");
        char c = s_[pos_];
        if (c == '{') return parseObject(out, depth);
        if (c == '[') return parseArray(out, depth);
        if (c == '"') {
            std::string str;
            if (!parseString(str)) return false;
            out = Value(std::move(str));
            return true;
        }
        if (c == 't') {
            if (!literal("true")) return fail("invalid literal");
            out = Value(true);
            return true;
        }
        if (c == 'f') {
            if (!literal("false")) return fail("invalid literal");
            out = Value(false);
            return true;
        }
        if (c == 'n') {
            if (!literal("null")) return fail("invalid literal");
            out = Value();
            return true;
        }
        return parseNumber(out);
    }

    bool parseNumber(Value& out) {
        size_t start = pos_;
        bool isInt = true;
        if (pos_ < s_.size() && s_[pos_] == '-') pos_++;
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c >= '0' && c <= '9') {
                pos_++;
            } else if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                isInt = false;
                pos_++;
            } else {
                break;
            }
        }
        if (pos_ == start) return fail("unexpected character");
        std::string num = s_.substr(start, pos_ - start);
        char* end = nullptr;
        if (isInt) {
            long long v = strtoll(num.c_str(), &end, 10);
            if (!end || *end) return fail("invalid number");
            out = Value(v);
        } else {
            double v = strtod(num.c_str(), &end);
            if (!end || *end) return fail("invalid number");
            out = Value(v);
        }
        return true;
    }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(char(cp));
        } else if (cp < 0x800) {
            out.push_back(char(0xC0 | (cp >> 6)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(char(0xE0 | (cp >> 12)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (cp >> 18)));
            out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        }
    }

    bool parseHex4(uint32_t& out) {
        if (pos_ + 4 > s_.size()) return fail("bad escape");
        out = 0;
        for (int i = 0; i < 4; i++) {
            char c = s_[pos_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') out |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= uint32_t(c - 'A' + 10);
            else return fail("bad escape");
        }
        return true;
    }

    bool parseString(std::string& out) {
        pos_++; // opening quote
        while (true) {
            if (pos_ >= s_.size()) return fail("unterminated string");
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= s_.size()) return fail("unterminated string");
            char e = s_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp;
                    if (!parseHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 6 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        size_t save = pos_;
                        pos_ += 2;
                        uint32_t lo;
                        if (parseHex4(lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            pos_ = save;
                            cp = 0xFFFD;
                        }
                    } else if (cp >= 0xD800 && cp <= 0xDFFF) {
                        cp = 0xFFFD;
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return fail("bad escape");
            }
        }
    }

    bool parseArray(Value& out, int depth) {
        pos_++;
        out = Value::array();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            pos_++;
            return true;
        }
        while (true) {
            skipWs();
            Value v;
            if (!parseValue(v, depth + 1)) return false;
            out.arr_.push_back(std::move(v));
            skipWs();
            if (pos_ >= s_.size()) return fail("unterminated array");
            char c = s_[pos_++];
            if (c == ']') return true;
            if (c != ',') return fail("expected ',' in array");
        }
    }

    bool parseObject(Value& out, int depth) {
        pos_++;
        out = Value::object();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            pos_++;
            return true;
        }
        while (true) {
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != '"') return fail("expected key");
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return fail("expected ':'");
            pos_++;
            skipWs();
            Value v;
            if (!parseValue(v, depth + 1)) return false;
            out.obj_.emplace_back(std::move(key), std::move(v));
            skipWs();
            if (pos_ >= s_.size()) return fail("unterminated object");
            char c = s_[pos_++];
            if (c == '}') return true;
            if (c != ',') return fail("expected ',' in object");
        }
    }

    const std::string& s_;
    size_t pos_ = 0;
    std::string error_;
};

bool parse(const std::string& text, Value& out, std::string* error) {
    Parser p(text);
    return p.parseDocument(out, error);
}

} // namespace json
