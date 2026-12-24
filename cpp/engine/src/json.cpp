#include "bg/json.hpp"

#include <fstream>
#include <sstream>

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

    Value document() {
        Value v = value();
        skipSpace();
        if (at_ != text_.size()) fail("unexpected text after the document");
        return v;
    }

private:
    [[noreturn]] void fail(const std::string& what) const {
        int line = 1;
        for (size_t i = 0; i < at_ && i < text_.size(); i++) line += text_[i] == '\n' ? 1 : 0;
        throw ParseError("JSON line " + std::to_string(line) + ": " + what);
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

    void expect(char c) {
        if (peek() != c) fail(std::string("expected '") + c + "'");
        at_++;
    }

    bool literal(std::string_view word) {
        if (text_.substr(at_, word.size()) != word) return false;
        at_ += word.size();
        return true;
    }

    Value value() {
        Value v;
        const char c = peek();
        if (c == '{') {
            v.kind_ = Value::Kind::Object;
            at_++;
            if (peek() == '}') {
                at_++;
                return v;
            }
            for (;;) {
                if (peek() != '"') fail("expected a member name");
                std::string name = string();
                expect(':');
                v.members_.emplace_back(std::move(name), value());
                if (peek() == ',') {
                    at_++;
                    if (peek() == '}') { // tolerate a trailing comma
                        at_++;
                        return v;
                    }
                    continue;
                }
                expect('}');
                return v;
            }
        }
        if (c == '[') {
            v.kind_ = Value::Kind::Array;
            at_++;
            if (peek() == ']') {
                at_++;
                return v;
            }
            for (;;) {
                v.array_.push_back(value());
                if (peek() == ',') {
                    at_++;
                    if (peek() == ']') {
                        at_++;
                        return v;
                    }
                    continue;
                }
                expect(']');
                return v;
            }
        }
        if (c == '"') {
            v.kind_ = Value::Kind::String;
            v.string_ = string();
            return v;
        }
        if (c == '-' || (c >= '0' && c <= '9')) return number();
        if (literal("true")) {
            v.kind_ = Value::Kind::Bool;
            v.bool_ = true;
            return v;
        }
        if (literal("false")) {
            v.kind_ = Value::Kind::Bool;
            return v;
        }
        if (literal("null")) return v;
        fail("unexpected character");
    }

    Value number() {
        Value v;
        v.kind_ = Value::Kind::Number;
        const size_t start = at_;
        bool negative = false;
        if (text_[at_] == '-') {
            negative = true;
            at_++;
        }
        int64_t mantissa = 0;
        int64_t den = 1;
        bool digits = false;
        auto addDigit = [&](char d, bool fraction) {
            digits = true;
            if (fraction && den >= 1000000000) return; // beyond 9 decimals: dropped
            if (mantissa > (INT64_MAX - 9) / 10) fail("number too large");
            mantissa = mantissa * 10 + (d - '0');
            if (fraction) den *= 10;
        };
        while (at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9') addDigit(text_[at_++], false);
        if (at_ < text_.size() && text_[at_] == '.') {
            at_++;
            while (at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9') addDigit(text_[at_++], true);
        }
        if (!digits) fail("malformed number");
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
                    if (mantissa > INT64_MAX / 10) fail("number too large");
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
        return v;
    }

    std::string string() {
        expect('"');
        std::string out;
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
                if (at_ + 4 > text_.size()) fail("bad \\u escape");
                const unsigned code = static_cast<unsigned>(std::stoul(std::string(text_.substr(at_, 4)), nullptr, 16));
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
        if (at_ >= text_.size()) fail("unterminated string");
        at_++;
        return out;
    }

    std::string_view text_;
    size_t at_ = 0;
};

Value parse(std::string_view text) {
    // Skip a UTF-8 byte order mark.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text.remove_prefix(3);
    return Parser(text).document();
}

Value parseFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    try {
        return parse(buffer.str());
    } catch (const ParseError& e) {
        throw ParseError(path + ": " + e.what());
    }
}

} // namespace bg::json
