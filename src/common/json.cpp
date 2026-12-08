#include "common/json.hpp"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace common {

static void escape_json_str(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

void JsonValue::dump_impl(std::string& out, int indent, int depth) const {
    auto pad = [&](int d) {
        if (indent >= 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(indent * d), ' ');
        }
    };
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += (bool_val_ ? "true" : "false"); break;
        case Type::Int: out += std::to_string(int_val_); break;
        case Type::Double: {
            std::ostringstream oss;
            oss << double_val_;
            out += oss.str();
            break;
        }
        case Type::String: escape_json_str(str_val_, out); break;
        case Type::Array: {
            out.push_back('[');
            for (size_t i = 0; i < arr_val_.size(); ++i) {
                if (i > 0) out.push_back(',');
                if (indent >= 0) pad(depth + 1);
                arr_val_[i].dump_impl(out, indent, depth + 1);
            }
            if (!arr_val_.empty() && indent >= 0) pad(depth);
            out.push_back(']');
            break;
        }
        case Type::Object: {
            out.push_back('{');
            size_t i = 0;
            for (const auto& kv : obj_val_) {
                if (i++ > 0) out.push_back(',');
                if (indent >= 0) pad(depth + 1);
                escape_json_str(kv.first, out);
                out.push_back(':');
                if (indent >= 0) out.push_back(' ');
                kv.second.dump_impl(out, indent, depth + 1);
            }
            if (!obj_val_.empty() && indent >= 0) pad(depth);
            out.push_back('}');
            break;
        }
    }
}

std::string JsonValue::dump(int indent) const {
    std::string out;
    dump_impl(out, indent, 0);
    return out;
}

namespace {
class Parser {
public:
    explicit Parser(const std::string& s) : s_(s), pos_(0) {}

    JsonValue parse_root() {
        skip_ws();
        JsonValue v = parse_val();
        skip_ws();
        if (pos_ != s_.size()) throw std::runtime_error("Trailing characters in JSON");
        return v;
    }

private:
    const std::string& s_;
    size_t pos_;

    void skip_ws() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    char peek() const { return pos_ < s_.size() ? s_[pos_] : '\0'; }
    char get() {
        if (pos_ >= s_.size()) throw std::runtime_error("Unexpected EOF in JSON");
        return s_[pos_++];
    }

    JsonValue parse_val() {
        skip_ws();
        char c = peek();
        if (c == 'n') return parse_null();
        if (c == 't' || c == 'f') return parse_bool();
        if (c == '"') return JsonValue(parse_str());
        if (c == '[') return parse_arr();
        if (c == '{') return parse_obj();
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parse_num();
        throw std::runtime_error("Invalid JSON value");
    }

    JsonValue parse_null() {
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; return JsonValue(nullptr); }
        throw std::runtime_error("Invalid null");
    }

    JsonValue parse_bool() {
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; return JsonValue(true); }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; return JsonValue(false); }
        throw std::runtime_error("Invalid bool");
    }

    std::string parse_str() {
        if (get() != '"') throw std::runtime_error("Expected '\"'");
        std::string out;
        while (pos_ < s_.size()) {
            char c = get();
            if (c == '"') return out;
            if (c == '\\') {
                char e = get();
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
                        if (pos_ + 4 > s_.size()) throw std::runtime_error("Invalid \\u escape");
                        unsigned int cp = std::stoul(s_.substr(pos_, 4), nullptr, 16);
                        pos_ += 4;
                        if (cp < 0x80) out.push_back(static_cast<char>(cp));
                        else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        throw std::runtime_error("Unterminated string");
    }

    JsonValue parse_num() {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        bool is_float = false;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            is_float = true;
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        std::string num_str = s_.substr(start, pos_ - start);
        if (is_float) return JsonValue(std::stod(num_str));
        return JsonValue(static_cast<int64_t>(std::stoll(num_str)));
    }

    JsonValue parse_arr() {
        get(); // '['
        JsonValue::Array arr;
        skip_ws();
        if (peek() == ']') { get(); return JsonValue(std::move(arr)); }
        while (true) {
            arr.push_back(parse_val());
            skip_ws();
            char c = get();
            if (c == ']') break;
            if (c != ',') throw std::runtime_error("Expected ',' or ']' in array");
        }
        return JsonValue(std::move(arr));
    }

    JsonValue parse_obj() {
        get(); // '{'
        JsonValue::Object obj;
        skip_ws();
        if (peek() == '}') { get(); return JsonValue(std::move(obj)); }
        while (true) {
            skip_ws();
            std::string key = parse_str();
            skip_ws();
            if (get() != ':') throw std::runtime_error("Expected ':' in object");
            obj[key] = parse_val();
            skip_ws();
            char c = get();
            if (c == '}') break;
            if (c != ',') throw std::runtime_error("Expected ',' or '}' in object");
        }
        return JsonValue(std::move(obj));
    }
};
} // namespace

JsonValue JsonValue::parse(const std::string& text) {
    Parser p(text);
    return p.parse_root();
}

} // namespace common
