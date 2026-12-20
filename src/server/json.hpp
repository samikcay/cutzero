#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cutzero {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;

    JsonValue() : type_(Type::Null) {}
    JsonValue(std::nullptr_t) : type_(Type::Null) {}
    JsonValue(bool b) : type_(Type::Bool), bool_val_(b) {}
    JsonValue(int v) : type_(Type::Number), num_val_(static_cast<double>(v)) {}
    JsonValue(long v) : type_(Type::Number), num_val_(static_cast<double>(v)) {}
    JsonValue(long long v) : type_(Type::Number), num_val_(static_cast<double>(v)) {}
    JsonValue(unsigned int v) : type_(Type::Number), num_val_(static_cast<double>(v)) {}
    JsonValue(unsigned long v) : type_(Type::Number), num_val_(static_cast<double>(v)) {}
    JsonValue(unsigned long long v) : type_(Type::Number), num_val_(static_cast<double>(v)) {}
    JsonValue(double v) : type_(Type::Number), num_val_(std::isfinite(v) ? v : 0.0) {}
    JsonValue(const char* s) : type_(Type::String), str_val_(s ? s : "") {}
    JsonValue(std::string s) : type_(Type::String), str_val_(std::move(s)) {}
    JsonValue(Array a) : type_(Type::Array), arr_val_(std::move(a)) {}
    JsonValue(Object o) : type_(Type::Object), obj_val_(std::move(o)) {}

    static JsonValue make_array() { return JsonValue(Array{}); }
    static JsonValue make_object() { return JsonValue(Object{}); }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool fallback = false) const {
        if (type_ == Type::Bool) return bool_val_;
        if (type_ == Type::Number) return num_val_ != 0.0;
        if (type_ == Type::String) return str_val_ == "true" || str_val_ == "1";
        return fallback;
    }

    double as_double(double fallback = 0.0) const {
        if (type_ == Type::Number) return std::isfinite(num_val_) ? num_val_ : fallback;
        if (type_ == Type::Bool) return bool_val_ ? 1.0 : 0.0;
        if (type_ == Type::String) {
            char* end = nullptr;
            double v = std::strtod(str_val_.c_str(), &end);
            if (end != str_val_.c_str() && std::isfinite(v)) return v;
        }
        return fallback;
    }

    int as_int(int fallback = 0) const {
        if (type_ == Type::Number || type_ == Type::String || type_ == Type::Bool) {
            return static_cast<int>(std::llround(as_double(static_cast<double>(fallback))));
        }
        return fallback;
    }

    long long as_int64(long long fallback = 0) const {
        if (type_ == Type::Number || type_ == Type::String || type_ == Type::Bool) {
            return std::llround(as_double(static_cast<double>(fallback)));
        }
        return fallback;
    }

    std::string as_string(const std::string& fallback = "") const {
        if (type_ == Type::String) return str_val_;
        if (type_ == Type::Bool) return bool_val_ ? "true" : "false";
        if (type_ == Type::Number) {
            std::ostringstream oss;
            oss << num_val_;
            return oss.str();
        }
        return fallback;
    }

    const Array& as_array() const {
        static const Array empty{};
        return type_ == Type::Array ? arr_val_ : empty;
    }

    Array& mutable_array() {
        if (type_ != Type::Array) {
            type_ = Type::Array;
            arr_val_.clear();
        }
        return arr_val_;
    }

    const Object& as_object() const {
        static const Object empty{};
        return type_ == Type::Object ? obj_val_ : empty;
    }

    Object& mutable_object() {
        if (type_ != Type::Object) {
            type_ = Type::Object;
            obj_val_.clear();
        }
        return obj_val_;
    }

    bool has(const std::string& key) const {
        return type_ == Type::Object && obj_val_.find(key) != obj_val_.end();
    }

    const JsonValue& get(const std::string& key) const {
        static const JsonValue null_val{};
        if (type_ != Type::Object) return null_val;
        auto it = obj_val_.find(key);
        return it == obj_val_.end() ? null_val : it->second;
    }

    JsonValue& operator[](const std::string& key) {
        if (type_ != Type::Object) {
            type_ = Type::Object;
            obj_val_.clear();
        }
        return obj_val_[key];
    }

    void push_back(JsonValue val) {
        if (type_ != Type::Array) {
            type_ = Type::Array;
            arr_val_.clear();
        }
        arr_val_.push_back(std::move(val));
    }

    std::string serialize(int precision = 4) const {
        std::ostringstream oss;
        oss << std::setprecision(precision) << std::fixed;
        write_to(oss, precision);
        return oss.str();
    }

    static bool parse(std::string_view input, JsonValue& out, std::string& error) {
        Parser p{input, 0};
        p.skip_ws();
        if (!p.parse_value(out, 0, error)) return false;
        p.skip_ws();
        if (p.pos != p.s.size()) {
            error = "Unexpected trailing characters at position " + std::to_string(p.pos);
            return false;
        }
        return true;
    }

private:
    Type type_ = Type::Null;
    bool bool_val_ = false;
    double num_val_ = 0.0;
    std::string str_val_;
    Array arr_val_;
    Object obj_val_;

    static void escape_string(std::ostringstream& oss, const std::string& s) {
        oss << '"';
        for (unsigned char c : s) {
            switch (c) {
                case '"': oss << "\\\""; break;
                case '\\': oss << "\\\\"; break;
                case '\b': oss << "\\b"; break;
                case '\f': oss << "\\f"; break;
                case '\n': oss << "\\n"; break;
                case '\r': oss << "\\r"; break;
                case '\t': oss << "\\t"; break;
                default:
                    if (c < 0x20) {
                        static const char hex[] = "0123456789abcdef";
                        oss << "\\u00" << hex[(c >> 4) & 0xF] << hex[c & 0xF];
                    } else {
                        oss << static_cast<char>(c);
                    }
                    break;
            }
        }
        oss << '"';
    }

    static void format_number(std::ostringstream& oss, double v, int precision) {
        if (!std::isfinite(v)) {
            oss << "0";
            return;
        }
        double rounded = std::round(v);
        if (std::fabs(v - rounded) < 1e-9 && std::fabs(v) < 1e15) {
            oss << static_cast<long long>(rounded);
            return;
        }
        std::ostringstream tmp;
        tmp << std::fixed << std::setprecision(precision) << v;
        std::string str = tmp.str();
        while (!str.empty() && str.back() == '0') str.pop_back();
        if (!str.empty() && str.back() == '.') str.pop_back();
        if (str.empty() || str == "-0") str = "0";
        oss << str;
    }

    void write_to(std::ostringstream& oss, int precision) const {
        switch (type_) {
            case Type::Null:
                oss << "null";
                break;
            case Type::Bool:
                oss << (bool_val_ ? "true" : "false");
                break;
            case Type::Number:
                format_number(oss, num_val_, precision);
                break;
            case Type::String:
                escape_string(oss, str_val_);
                break;
            case Type::Array: {
                oss << '[';
                for (std::size_t i = 0; i < arr_val_.size(); ++i) {
                    if (i > 0) oss << ',';
                    arr_val_[i].write_to(oss, precision);
                }
                oss << ']';
                break;
            }
            case Type::Object: {
                oss << '{';
                bool first = true;
                for (const auto& [k, v] : obj_val_) {
                    if (!first) oss << ',';
                    first = false;
                    escape_string(oss, k);
                    oss << ':';
                    v.write_to(oss, precision);
                }
                oss << '}';
                break;
            }
        }
    }

    struct Parser {
        std::string_view s;
        std::size_t pos = 0;
        static constexpr int MAX_DEPTH = 64;

        void skip_ws() {
            while (pos < s.size()) {
                char c = s[pos];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos;
                else break;
            }
        }

        bool match(std::string_view lit) {
            if (s.substr(pos, lit.size()) == lit) {
                pos += lit.size();
                return true;
            }
            return false;
        }

        static void append_utf8(std::string& out, unsigned int cp) {
            if (cp <= 0x7F) {
                out.push_back(static_cast<char>(cp));
            } else if (cp <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0xFFFF) {
                out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0x10FFFF) {
                out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }

        bool parse_hex4(unsigned int& out) {
            if (pos + 4 > s.size()) return false;
            out = 0;
            for (int i = 0; i < 4; ++i) {
                char c = s[pos++];
                out <<= 4;
                if (c >= '0' && c <= '9') out |= static_cast<unsigned int>(c - '0');
                else if (c >= 'a' && c <= 'f') out |= static_cast<unsigned int>(10 + c - 'a');
                else if (c >= 'A' && c <= 'F') out |= static_cast<unsigned int>(10 + c - 'A');
                else return false;
            }
            return true;
        }

        bool parse_string(std::string& out, std::string& error) {
            if (pos >= s.size() || s[pos] != '"') {
                error = "Expected '\"' at position " + std::to_string(pos);
                return false;
            }
            ++pos;
            out.clear();
            while (pos < s.size()) {
                char c = s[pos++];
                if (c == '"') return true;
                if (c == '\\') {
                    if (pos >= s.size()) {
                        error = "Unterminated escape sequence";
                        return false;
                    }
                    char e = s[pos++];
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
                            unsigned int cp = 0;
                            if (!parse_hex4(cp)) {
                                error = "Invalid unicode escape";
                                return false;
                            }
                            if (cp >= 0xD800 && cp <= 0xDBFF && pos + 2 <= s.size() &&
                                s[pos] == '\\' && s[pos + 1] == 'u') {
                                pos += 2;
                                unsigned int low = 0;
                                if (!parse_hex4(low) || low < 0xDC00 || low > 0xDFFF) {
                                    error = "Invalid surrogate pair";
                                    return false;
                                }
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            }
                            append_utf8(out, cp);
                            break;
                        }
                        default:
                            error = "Unknown escape character";
                            return false;
                    }
                } else {
                    out.push_back(c);
                }
            }
            error = "Unterminated string";
            return false;
        }

        bool parse_number(JsonValue& out, std::string& error) {
            std::size_t start = pos;
            if (pos < s.size() && s[pos] == '-') ++pos;
            if (pos >= s.size()) {
                error = "Invalid number";
                return false;
            }
            if (s[pos] == '0') {
                ++pos;
            } else if (s[pos] >= '1' && s[pos] <= '9') {
                while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
            } else {
                error = "Invalid number syntax at position " + std::to_string(pos);
                return false;
            }
            if (pos < s.size() && s[pos] == '.') {
                ++pos;
                if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') {
                    error = "Invalid fraction in number";
                    return false;
                }
                while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
            }
            if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
                ++pos;
                if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
                if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') {
                    error = "Invalid exponent in number";
                    return false;
                }
                while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
            }
            std::string token(s.substr(start, pos - start));
            char* end = nullptr;
            double v = std::strtod(token.c_str(), &end);
            if (end != token.c_str() + token.size() || !std::isfinite(v)) {
                error = "Number out of range";
                return false;
            }
            out = JsonValue(v);
            return true;
        }

        bool parse_array(JsonValue& out, int depth, std::string& error) {
            ++pos; // skip '['
            out = JsonValue::make_array();
            skip_ws();
            if (pos < s.size() && s[pos] == ']') {
                ++pos;
                return true;
            }
            while (pos < s.size()) {
                skip_ws();
                JsonValue elem;
                if (!parse_value(elem, depth + 1, error)) return false;
                out.push_back(std::move(elem));
                skip_ws();
                if (pos >= s.size()) break;
                if (s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (s[pos] == ']') {
                    ++pos;
                    return true;
                }
                error = "Expected ',' or ']' at position " + std::to_string(pos);
                return false;
            }
            error = "Unterminated array";
            return false;
        }

        bool parse_object(JsonValue& out, int depth, std::string& error) {
            ++pos; // skip '{'
            out = JsonValue::make_object();
            skip_ws();
            if (pos < s.size() && s[pos] == '}') {
                ++pos;
                return true;
            }
            while (pos < s.size()) {
                skip_ws();
                std::string key;
                if (!parse_string(key, error)) return false;
                skip_ws();
                if (pos >= s.size() || s[pos] != ':') {
                    error = "Expected ':' after object key at position " + std::to_string(pos);
                    return false;
                }
                ++pos;
                skip_ws();
                JsonValue val;
                if (!parse_value(val, depth + 1, error)) return false;
                out[key] = std::move(val);
                skip_ws();
                if (pos >= s.size()) break;
                if (s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (s[pos] == '}') {
                    ++pos;
                    return true;
                }
                error = "Expected ',' or '}' at position " + std::to_string(pos);
                return false;
            }
            error = "Unterminated object";
            return false;
        }

        bool parse_value(JsonValue& out, int depth, std::string& error) {
            if (depth > MAX_DEPTH) {
                error = "Maximum JSON nesting depth exceeded";
                return false;
            }
            skip_ws();
            if (pos >= s.size()) {
                error = "Unexpected end of JSON input";
                return false;
            }
            char c = s[pos];
            if (c == 'n') {
                if (!match("null")) { error = "Invalid token"; return false; }
                out = JsonValue(nullptr);
                return true;
            }
            if (c == 't') {
                if (!match("true")) { error = "Invalid token"; return false; }
                out = JsonValue(true);
                return true;
            }
            if (c == 'f') {
                if (!match("false")) { error = "Invalid token"; return false; }
                out = JsonValue(false);
                return true;
            }
            if (c == '"') {
                std::string str;
                if (!parse_string(str, error)) return false;
                out = JsonValue(std::move(str));
                return true;
            }
            if (c == '[') return parse_array(out, depth, error);
            if (c == '{') return parse_object(out, depth, error);
            if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out, error);
            error = std::string("Unexpected character '") + c + "' at position " + std::to_string(pos);
            return false;
        }
    };
};

} // namespace cutzero
