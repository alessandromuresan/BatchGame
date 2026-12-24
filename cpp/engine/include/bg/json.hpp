#pragma once
// A small JSON reader for tuning data. Numbers stay exact decimals (mantissa x 10^exponent):
// the simulation turns them into its scalar with ScalarOps::ratio, and never sees a binary
// floating-point value, so "0.35" means the same on every machine.
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bg::json {

/// An exact decimal: value = num / den, den a power of ten (at most 10^9).
struct Decimal {
    int64_t num = 0;
    int64_t den = 1;
    friend constexpr bool operator==(Decimal, Decimal) = default;
};

class ParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Value {
public:
    enum class Kind { Null, Bool, Number, String, Array, Object };

    Value() = default;

    Kind kind() const { return kind_; }
    bool isNull() const { return kind_ == Kind::Null; }
    bool isNumber() const { return kind_ == Kind::Number; }
    bool isString() const { return kind_ == Kind::String; }
    bool isArray() const { return kind_ == Kind::Array; }
    bool isObject() const { return kind_ == Kind::Object; }

    bool asBool(bool fallback = false) const { return kind_ == Kind::Bool ? bool_ : fallback; }
    Decimal asDecimal(Decimal fallback = {}) const { return kind_ == Kind::Number ? number_ : fallback; }
    /// Rounds a fractional number half away from zero.
    int64_t asInt(int64_t fallback = 0) const;
    const std::string& asString() const { return kind_ == Kind::String ? string_ : emptyString(); }
    std::string asString(const std::string& fallback) const { return kind_ == Kind::String ? string_ : fallback; }
    /// The number exactly as written (presentation code may parse it as a float).
    const std::string& numberText() const { return kind_ == Kind::Number ? string_ : emptyString(); }

    /// Arrays: elements. Objects: member values, in file order.
    size_t size() const { return kind_ == Kind::Array ? array_.size() : kind_ == Kind::Object ? members_.size() : 0; }
    const Value& operator[](size_t index) const { return index < array_.size() ? array_[index] : null(); }
    const std::vector<Value>& items() const { return array_; }

    /// Objects: the member, or a null value when it is missing.
    const Value& operator[](std::string_view key) const;
    bool has(std::string_view key) const { return !(*this)[key].isNull(); }
    const std::vector<std::pair<std::string, Value>>& members() const { return members_; }

    static const Value& null();

private:
    friend class Parser;
    static const std::string& emptyString();

    Kind kind_ = Kind::Null;
    bool bool_ = false;
    Decimal number_{};
    std::string string_;
    std::vector<Value> array_;
    std::vector<std::pair<std::string, Value>> members_;
};

/// Throws ParseError (with the line number) on malformed input.
Value parse(std::string_view text);

/// Reads and parses a file. Throws std::runtime_error if it cannot be read.
Value parseFile(const std::string& path);

} // namespace bg::json
