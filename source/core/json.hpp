#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int v) : type_(Type::Number), int_(v), num_(v), isInt_(true) {}
    Value(long v) : type_(Type::Number), int_(v), num_(double(v)), isInt_(true) {}
    Value(long long v) : type_(Type::Number), int_(v), num_(double(v)), isInt_(true) {}
    Value(unsigned v) : type_(Type::Number), int_(v), num_(double(v)), isInt_(true) {}
    Value(unsigned long v) : type_(Type::Number), int_(int64_t(v)), num_(double(v)), isInt_(true) {}
    Value(unsigned long long v) : type_(Type::Number), int_(int64_t(v)), num_(double(v)), isInt_(true) {}
    Value(double v) : type_(Type::Number), int_(int64_t(v)), num_(v), isInt_(false) {}
    Value(const char* s) : type_(Type::String), str_(s) {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}

    static Value array();
    static Value object();

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    int64_t asInt(int64_t fallback = 0) const;
    double asNumber(double fallback = 0) const { return type_ == Type::Number ? num_ : fallback; }
    const std::string& asString() const;
    std::string asString(const std::string& fallback) const { return type_ == Type::String ? str_ : fallback; }

    // Object access. Missing keys yield a null value.
    const Value& operator[](const std::string& key) const;
    bool has(const std::string& key) const;
    Value& set(const std::string& key, Value v);
    const std::vector<std::pair<std::string, Value>>& members() const { return obj_; }

    // Array access.
    size_t size() const { return type_ == Type::Array ? arr_.size() : obj_.size(); }
    const Value& at(size_t i) const;
    void push(Value v);
    const std::vector<Value>& elements() const { return arr_; }

    std::string dump() const;

private:
    friend class Parser;
    void dumpTo(std::string& out) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    int64_t int_ = 0;
    double num_ = 0;
    bool isInt_ = false;
    std::string str_;
    std::vector<Value> arr_;
    std::vector<std::pair<std::string, Value>> obj_;
};

bool parse(const std::string& text, Value& out, std::string* error = nullptr);

} // namespace json
