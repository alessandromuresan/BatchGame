#include "bg/json.hpp"

#include <algorithm>
#include <charconv>

namespace bg::json {

const Value& Value::null() {
    static const Value v;
    return v;
}

const std::string& Value::emptyString() {
    static const std::string s;
    return s;
}

int64_t Value::asInt(int64_t fallback) const {
    if (kind_ == Kind::Bool) return bool_ ? 1 : 0;
    if (kind_ != Kind::Number) return fallback;
    const int64_t half = number_.den / 2;
    return number_.num >= 0 ? (number_.num + half) / number_.den : -((-number_.num + half) / number_.den);
}

const Value& Value::operator[](std::string_view key) const {
    for (const auto& [name, value] : members_)
        if (name == key) return value;
    return null();
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Error document(Value* result) {
        if (Error e = value(result); e != Error::None) return e;
        skipSpace();
        if (at_ != text_.size()) return fail("unexpected text after the document");
        return Error::None;
    }

private:
    Error fail(const std::string& what) const {
        int line = 1;
        for (size_t i = 0; i < at_ && i < text_.size(); i++) line += text_[i] == '\n' ? 1 : 0;
        logError("json", ("line " + std::to_string(line) + ": " + what).c_str());
        return Error::BadFormat;
    }

    void skipSpace() {
        while (at_ < text_.size()) {
            const char c = text_[at_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                at_++;
            } else if (c == '/' && at_ + 1 < text_.size() && text_[at_ + 1] == '/') { // tolerate comments
                while (at_ < text_.size() && text_[at_] != '\n') at_++;
            } else {
                break;
            }
        }
    }

    char peek() {
        skipSpace();
        return at_ < text_.size() ? text_[at_] : '\0';
    }

    Error expect(char c) {
        if (peek() != c) return fail(std::string("expected '") + c + "'");
        at_++;
        return Error::None;
    }

    bool literal(std::string_view word) {
        if (text_.substr(at_, word.size()) != word) return false;
        at_ += word.size();
        return true;
    }

    /// `result` must be a fresh Value.
    Error value(Value* result) {
        Value& v = *result;
        const char c = peek();
        if (c == '{') return object(result);
        if (c == '[') return array(result);
        if (c == '"') {
            v.kind_ = Value::Kind::String;
            return string(&v.string_);
        }
        if (c == '-' || (c >= '0' && c <= '9')) return number(result);
        if (literal("true")) {
            v.kind_ = Value::Kind::Bool;
            v.bool_ = true;
            return Error::None;
        }
        if (literal("false")) {
            v.kind_ = Value::Kind::Bool;
            return Error::None;
        }
        if (literal("null")) return Error::None;
        return fail("unexpected character");
    }

    /// After an element: a comma continues the list (a trailing one is tolerated), `close` ends it.
    Error endOfElement(char close, bool* done) {
        *done = false;
        if (peek() == ',') {
            at_++;
            if (peek() != close) return Error::None;
        }
        *done = true;
        return expect(close);
    }

    Error object(Value* result) {
        result->kind_ = Value::Kind::Object;
        at_++;
        bool done = peek() == '}';
        if (done) at_++;
        while (!done) {
            if (peek() != '"') return fail("expected a member name");
            auto& [name, member] = result->members_.emplace_back();
            if (Error e = string(&name); e != Error::None) return e;
            if (Error e = expect(':'); e != Error::None) return e;
            if (Error e = value(&member); e != Error::None) return e;
            if (Error e = endOfElement('}', &done); e != Error::None) return e;
        }
        return Error::None;
    }

    Error array(Value* result) {
        result->kind_ = Value::Kind::Array;
        at_++;
        bool done = peek() == ']';
        if (done) at_++;
        while (!done) {
            if (Error e = value(&result->array_.emplace_back()); e != Error::None) return e;
            if (Error e = endOfElement(']', &done); e != Error::None) return e;
        }
        return Error::None;
    }

    Error number(Value* result) {
        Value& v = *result;
        v.kind_ = Value::Kind::Number;
        const size_t start = at_;
        bool negative = false;
        if (text_[at_] == '-') {
            negative = true;
            at_++;
        }
        int64_t mantissa = 0;
        int64_t den = 1;
        bool digits = false, tooLarge = false;
        auto addDigit = [&](char d, bool fraction) {
            digits = true;
            if (fraction && den >= 1000000000) return; // beyond 9 decimals: dropped
            if (mantissa > (INT64_MAX - 9) / 10) {
                tooLarge = true;
                return;
            }
            mantissa = mantissa * 10 + (d - '0');
            if (fraction) den *= 10;
        };
        while (at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9') addDigit(text_[at_++], false);
        if (at_ < text_.size() && text_[at_] == '.') {
            at_++;
            while (at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9') addDigit(text_[at_++], true);
        }
        if (tooLarge) return fail("number too large");
        if (!digits) return fail("malformed number");
        if (at_ < text_.size() && (text_[at_] == 'e' || text_[at_] == 'E')) {
            at_++;
            bool expNegative = false;
            if (at_ < text_.size() && (text_[at_] == '+' || text_[at_] == '-')) expNegative = text_[at_++] == '-';
            int exponent = 0;
            while (at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9') exponent = std::min(exponent * 10 + (text_[at_++] - '0'), 30);
            for (int i = 0; i < exponent; i++) {
                if (expNegative) {
                    if (den < 1000000000) den *= 10;
                    else mantissa /= 10;
                } else if (den > 1) {
                    den /= 10;
                } else {
                    if (mantissa > INT64_MAX / 10) return fail("number too large");
                    mantissa *= 10;
                }
            }
        }
        // Normalize: 1.50 == 1.5.
        while (den > 1 && mantissa % 10 == 0) {
            mantissa /= 10;
            den /= 10;
        }
        v.number_ = {negative ? -mantissa : mantissa, den};
        v.string_ = std::string(text_.substr(start, at_ - start));
        return Error::None;
    }

    Error string(std::string* result) {
        if (Error e = expect('"'); e != Error::None) return e;
        std::string& out = *result;
        while (at_ < text_.size() && text_[at_] != '"') {
            char c = text_[at_++];
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ >= text_.size()) break;
            c = text_[at_++];
            switch (c) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (at_ + 4 > text_.size()) return fail("bad \\u escape");
                unsigned code = 0;
                const char* hex = text_.data() + at_;
                if (std::from_chars(hex, hex + 4, code, 16).ptr != hex + 4) return fail("bad \\u escape");
                at_ += 4;
                // UTF-8 (BMP only, which is all tuning data needs).
                if (code < 0x80) {
                    out += static_cast<char>(code);
                } else if (code < 0x800) {
                    out += static_cast<char>(0xC0 | (code >> 6));
                    out += static_cast<char>(0x80 | (code & 0x3F));
                } else {
                    out += static_cast<char>(0xE0 | (code >> 12));
                    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (code & 0x3F));
                }
                break;
            }
            default: out += c; break;
            }
        }
        if (at_ >= text_.size()) return fail("unterminated string");
        at_++;
        return Error::None;
    }

    std::string_view text_;
    size_t at_ = 0;
};

Error parse(std::string_view text, Value* result) {
    // Skip a UTF-8 byte order mark.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text.remove_prefix(3);
    *result = Value{};
    return Parser(text).document(result);
}

} // namespace bg::json
