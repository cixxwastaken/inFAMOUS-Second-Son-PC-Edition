// SecondSonPC — mod.json (see mod_manifest.h).
#include "mods/mod_manifest.h"

#include <cctype>
#include <map>

#include <fmt/format.h>
#include <sspc_plugin.h>

#include "app/product.h"

namespace SecondSon::Mods {

namespace {

/// A top-level JSON object's scalar values (strings as text, numbers and literals as their source text); nested
/// objects and arrays are checked for syntax and skipped.
class Reader {
public:
    explicit Reader(std::string_view text) : s_{text} {}

    bool ReadObject(std::map<std::string, std::string>& out, std::string& error) {
        Space();
        if (!Eat('{')) {
            return Fail("mod.json is not a JSON object", error);
        }
        Space();
        if (Eat('}')) {
            return End(error);
        }
        for (;;) {
            std::string key, value;
            Space();
            if (!String(key)) {
                return Fail("a key must be a string", error);
            }
            Space();
            if (!Eat(':')) {
                return Fail(fmt::format("':' expected after \"{}\"", key), error);
            }
            Space();
            bool scalar = true;
            if (!Value(value, scalar, 0)) {
                return Fail(fmt::format("bad value of \"{}\"", key), error);
            }
            if (scalar) {
                out[key] = std::move(value);
            }
            Space();
            if (Eat(',')) {
                continue;
            }
            if (Eat('}')) {
                return End(error);
            }
            return Fail("',' or '}' expected", error);
        }
    }

private:
    bool Fail(std::string what, std::string& error) {
        error = fmt::format("mod.json, byte {}: {}", i_, what);
        return false;
    }
    bool End(std::string& error) {
        Space();
        return i_ == s_.size() || Fail("text after the object", error);
    }
    void Space() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) {
            ++i_;
        }
    }
    bool Eat(char c) {
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    static void Utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    bool Hex4(unsigned& v) {
        if (i_ + 4 > s_.size()) {
            return false;
        }
        v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s_[i_++];
            v <<= 4;
            if (c >= '0' && c <= '9') {
                v |= c - '0';
            } else if (c >= 'a' && c <= 'f') {
                v |= c - 'a' + 10;
            } else if (c >= 'A' && c <= 'F') {
                v |= c - 'A' + 10;
            } else {
                return false;
            }
        }
        return true;
    }
    bool String(std::string& out) {
        if (!Eat('"')) {
            return false;
        }
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i_ >= s_.size()) {
                return false;
            }
            switch (s_[i_++]) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (!Hex4(cp)) {
                    return false;
                }
                if (cp >= 0xD800 && cp < 0xDC00) { // a surrogate pair
                    unsigned lo = 0;
                    if (!Eat('\\') || !Eat('u') || !Hex4(lo) || lo < 0xDC00 || lo >= 0xE000) {
                        return false;
                    }
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                Utf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        return false;
    }
    bool Literal(std::string_view word, std::string& out) {
        if (s_.substr(i_, word.size()) != word) {
            return false;
        }
        i_ += word.size();
        out = word;
        return true;
    }
    bool Number(std::string& out) {
        const size_t from = i_;
        Eat('-');
        size_t digits = 0;
        while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) {
            ++i_, ++digits;
        }
        if (digits == 0) {
            return false;
        }
        if (Eat('.')) {
            while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) {
                ++i_;
            }
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            ++i_;
            if (!Eat('+')) {
                Eat('-');
            }
            while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) {
                ++i_;
            }
        }
        out.assign(s_.substr(from, i_ - from));
        return true;
    }
    bool Value(std::string& out, bool& scalar, int depth) {
        if (depth > 64 || i_ >= s_.size()) {
            return false;
        }
        const char c = s_[i_];
        if (c == '"') {
            return String(out);
        }
        if (c == '{' || c == '[') {
            scalar = false;
            const char close = c == '{' ? '}' : ']';
            ++i_;
            Space();
            if (Eat(close)) {
                return true;
            }
            for (;;) {
                std::string ignored;
                bool inner = true;
                Space();
                if (c == '{') {
                    if (!String(ignored)) {
                        return false;
                    }
                    Space();
                    if (!Eat(':')) {
                        return false;
                    }
                    Space();
                }
                if (!Value(ignored, inner, depth + 1)) {
                    return false;
                }
                Space();
                if (Eat(',')) {
                    continue;
                }
                return Eat(close);
            }
        }
        if (c == 't') {
            return Literal("true", out);
        }
        if (c == 'f') {
            return Literal("false", out);
        }
        if (c == 'n') {
            return Literal("null", out);
        }
        return Number(out);
    }

    std::string_view s_;
    size_t i_ = 0;
};

std::filesystem::path Utf8Path(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

} // namespace

std::optional<Manifest> ParseManifest(std::string_view text, const std::filesystem::path& folder, std::string& error) {
    std::map<std::string, std::string> fields;
    if (!Reader(text).ReadObject(fields, error)) {
        return std::nullopt;
    }
    const auto get = [&](const char* key) {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string{} : it->second;
    };
    Manifest m;
    m.game = get("game");
    m.name = get("name");
    m.author = get("author");
    m.version = get("version");
    if (m.game != App::kModGameId) {
        error = fmt::format("\"game\" is \"{}\": a mod for this game has \"{}\"", m.game, App::kModGameId);
        return std::nullopt;
    }
    if (m.name.empty()) {
        error = "\"name\" is missing";
        return std::nullopt;
    }
    const std::string plugin = get("plugin");
    if (plugin.empty()) {
        return m;
    }
    const std::filesystem::path rel = Utf8Path(plugin).lexically_normal();
    bool escapes = rel.has_root_name() || rel.has_root_directory() || rel.empty();
    for (const auto& part : rel) {
        escapes = escapes || part == "..";
    }
    if (escapes) {
        error = fmt::format("\"plugin\" \"{}\" is not a file inside the mod's folder", plugin);
        return std::nullopt;
    }
    m.plugin = folder / rel;
    const std::string api = get("api");
    try {
        m.api = api.empty() ? 0 : std::stoi(api);
    } catch (const std::exception&) {
        m.api = 0;
    }
    if (m.api != SSPC_API_VERSION_MAJOR) {
        error = fmt::format("\"api\" is {}: this SecondSonPC loads plugins built for api {}",
                            api.empty() ? "missing" : api, SSPC_API_VERSION_MAJOR);
        return std::nullopt;
    }
    return m;
}

} // namespace SecondSon::Mods
