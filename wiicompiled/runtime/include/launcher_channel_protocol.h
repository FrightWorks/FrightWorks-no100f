#pragma once

// The RecompLauncher achievements channel, wire format only: pure, so tests/launcher_channel_protocol_tests.cpp checks
// it without a launcher. Written from RecompLauncher's public spec (elripalda/RecompAchievements docs/SPEC.md,
// version 1, "The channel"): one JSON object per line in both directions, the message type in "t". Our own code and
// names; the spec's open questions are listed in launcher_channel.h.

#include "json_escape.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

namespace LauncherChannel::Protocol {

// Longest inbound line kept. A launcher line holds at most a list (rules, leaderboards, a rich presence script), which
// this client ignores; anything longer is dropped up to its newline.
constexpr size_t kMaxInboundLine = size_t{1} << 20;
// Caps on outbound text. The spec sets none; RecompLauncher cuts a casual reason to 40 characters and presence to 128
// (as no100f-main read in its public code, 2026-12-05). An event name or casual reason over the cap is refused rather
// than cut, since a cut name would match nothing; presence text is cut here, at a character boundary, so the launcher
// has nothing left to cut.
constexpr size_t kMaxNameBytes = 256;
constexpr size_t kMaxCasualBytes = 40;
constexpr size_t kMaxPresenceBytes = 128;
// Deepest JSON nesting the inbound reader follows before calling a line invalid (no recursion limit = a stack
// overflow on a line of a million '[').
constexpr int kMaxJsonDepth = 64;

// Replaces every byte that isn't part of well-formed UTF-8 (RFC 3629: no overlongs, no surrogates, nothing past
// U+10FFFF) with U+FFFD, so a line is always valid JSON text whatever the game hands over.
inline std::string SanitizeUtf8(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    const size_t size = text.size();
    size_t i = 0;
    while (i < size) {
        const unsigned char lead = bytes[i];
        size_t length = 0;
        unsigned char low = 0x80;
        unsigned char high = 0xBF;
        if (lead < 0x80) {
            length = 1;
        } else if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            if (lead == 0xE0) low = 0xA0;   // overlong
            if (lead == 0xED) high = 0x9F;  // surrogates
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            if (lead == 0xF0) low = 0x90;   // overlong
            if (lead == 0xF4) high = 0x8F;  // past U+10FFFF
        }
        bool ok = length != 0 && i + length <= size;
        for (size_t k = 1; ok && k < length; ++k) {
            const unsigned char next = bytes[i + k];
            ok = k == 1 ? next >= low && next <= high : next >= 0x80 && next <= 0xBF;
        }
        if (ok) {
            out.append(text.data() + i, length);
            i += length;
        } else {
            out += "\xEF\xBF\xBD";
            ++i;
        }
    }
    return out;
}

// At most maxBytes of valid UTF-8, never splitting a character.
inline std::string TruncateUtf8(std::string text, size_t maxBytes) {
    if (text.size() <= maxBytes) return text;
    size_t end = maxBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    text.resize(end);
    return text;
}

// ---- Lines from the game ----------------------------------------------------------------------------------------

// What the hello line says about this client. The spec makes sdk, console and memory required and game, version
// optional, without saying what an events-only client that isn't the SDK puts in them (launcher_channel.h, gaps).
struct HelloInfo {
    std::string sdk;
    std::string console;
    uint32_t memory = 0;  // bytes of console memory the launcher may ask about; 0 = none (events only)
    std::string game;
    std::string version;
};

namespace Detail {
inline void AppendField(std::string& line, std::string_view key, std::string_view text) {
    line += ",\"";
    line += key;
    line += "\":\"";
    line += JsonText::Escape(SanitizeUtf8(text));
    line += '"';
}
inline void AppendField(std::string& line, std::string_view key, uint64_t value) {
    line += ",\"";
    line += key;
    line += "\":";
    line += std::to_string(value);
}
inline std::string Begin(std::string_view type) {
    std::string line = "{\"t\":\"";
    line += type;
    line += '"';
    return line;
}
inline std::string End(std::string line) {
    line += "}\n";
    return line;
}
}  // namespace Detail

inline std::string HelloLine(const HelloInfo& hello) {
    std::string line = Detail::Begin("hello");
    Detail::AppendField(line, "sdk", hello.sdk);
    Detail::AppendField(line, "console", hello.console);
    Detail::AppendField(line, "memory", uint64_t{hello.memory});
    if (!hello.game.empty()) Detail::AppendField(line, "game", hello.game);
    if (!hello.version.empty()) Detail::AppendField(line, "version", hello.version);
    return Detail::End(std::move(line));
}

inline std::string EventLine(std::string_view name, uint64_t frame) {
    std::string line = Detail::Begin("event");
    Detail::AppendField(line, "name", name);
    Detail::AppendField(line, "frame", frame);
    return Detail::End(std::move(line));
}

inline std::string SaveLoadedLine(uint64_t frame) {
    std::string line = Detail::Begin("save_loaded");
    Detail::AppendField(line, "frame", frame);
    return Detail::End(std::move(line));
}

inline std::string CasualLine(std::string_view reason) {
    std::string line = Detail::Begin("casual");
    Detail::AppendField(line, "reason", reason);
    return Detail::End(std::move(line));
}

inline std::string PresenceLine(std::string_view text) {
    std::string line = Detail::Begin("presence");
    Detail::AppendField(line, "text", TruncateUtf8(SanitizeUtf8(text), kMaxPresenceBytes));
    return Detail::End(std::move(line));
}

// ---- Lines from the launcher ------------------------------------------------------------------------------------

// Cuts the launcher's byte stream into lines. A line longer than kMaxInboundLine (or the cap given) is dropped whole,
// up to its newline; the lines after it are read normally. A trailing '\r' is taken off.
class LineSplitter {
public:
    explicit LineSplitter(size_t maxLine = kMaxInboundLine) : maxLine_(maxLine) {}

    template <typename OnLine>
    void Feed(const char* data, size_t size, OnLine&& onLine) {
        for (size_t i = 0; i < size;) {
            const void* found = std::memchr(data + i, '\n', size - i);
            const size_t end = found ? static_cast<size_t>(static_cast<const char*>(found) - data) : size;
            if (!skipping_) {
                if (pending_.size() + (end - i) > maxLine_) {
                    pending_.clear();
                    skipping_ = true;
                    ++dropped_;
                } else {
                    pending_.append(data + i, end - i);
                }
            }
            if (!found) break;
            if (!skipping_) {
                if (!pending_.empty() && pending_.back() == '\r') pending_.pop_back();
                onLine(std::string_view(pending_));
            }
            pending_.clear();
            skipping_ = false;
            i = end + 1;
        }
    }

    // Forget a part-read line (the connection it came from is gone).
    void Reset() {
        pending_.clear();
        skipping_ = false;
    }

    size_t dropped() const { return dropped_; }

private:
    size_t maxLine_;
    std::string pending_;
    bool skipping_ = false;
    size_t dropped_ = 0;
};

namespace Detail {

class JsonReader {
public:
    explicit JsonReader(std::string_view text) : text_(text) {}

    // The line's "t" when it is exactly one JSON object with a string "t" at the top; nullopt for anything else
    // (not JSON, not an object, no "t", a "t" that isn't a string, "t" twice, text after the object).
    std::optional<std::string> TopLevelType() {
        SkipSpace();
        if (!Take('{')) return std::nullopt;
        std::optional<std::string> type;
        bool duplicate = false;
        SkipSpace();
        if (!Take('}')) {
            for (;;) {
                SkipSpace();
                std::string key;
                if (!ReadString(&key)) return std::nullopt;
                SkipSpace();
                if (!Take(':')) return std::nullopt;
                SkipSpace();
                if (key == "t") {
                    std::string value;
                    if (Peek() != '"' || !ReadString(&value)) return std::nullopt;
                    duplicate = duplicate || type.has_value();
                    type = std::move(value);
                } else if (!SkipValue(1)) {
                    return std::nullopt;
                }
                SkipSpace();
                if (Take('}')) break;
                if (!Take(',')) return std::nullopt;
            }
        }
        SkipSpace();
        if (pos_ != text_.size() || duplicate) return std::nullopt;
        return type;
    }

private:
    char Peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }
    bool Take(char ch) {
        if (Peek() != ch || pos_ >= text_.size()) return false;
        ++pos_;
        return true;
    }
    void SkipSpace() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\r' || text_[pos_] == '\n')) {
            ++pos_;
        }
    }

    static int HexValue(char ch) {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    }
    bool ReadHex4(uint32_t& value) {
        if (pos_ + 4 > text_.size()) return false;
        value = 0;
        for (int k = 0; k < 4; ++k) {
            const int digit = HexValue(text_[pos_++]);
            if (digit < 0) return false;
            value = value << 4 | static_cast<uint32_t>(digit);
        }
        return true;
    }
    static void AppendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | cp >> 6);
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | cp >> 12);
            out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | cp >> 18);
            out += static_cast<char>(0x80 | (cp >> 12 & 0x3F));
            out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    // A JSON string; decoded into out when given. Lone surrogate escapes decode to U+FFFD.
    bool ReadString(std::string* out) {
        if (!Take('"')) return false;
        while (pos_ < text_.size()) {
            const char ch = text_[pos_++];
            if (ch == '"') return true;
            if (static_cast<unsigned char>(ch) < 0x20) return false;
            if (ch != '\\') {
                if (out) *out += ch;
                continue;
            }
            if (pos_ >= text_.size()) return false;
            const char escape = text_[pos_++];
            char plain = 0;
            switch (escape) {
            case '"': plain = '"'; break;
            case '\\': plain = '\\'; break;
            case '/': plain = '/'; break;
            case 'b': plain = '\b'; break;
            case 'f': plain = '\f'; break;
            case 'n': plain = '\n'; break;
            case 'r': plain = '\r'; break;
            case 't': plain = '\t'; break;
            case 'u': {
                uint32_t cp = 0;
                if (!ReadHex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 6 <= text_.size() && text_[pos_] == '\\' &&
                    text_[pos_ + 1] == 'u') {
                    const size_t save = pos_;
                    pos_ += 2;
                    uint32_t low = 0;
                    if (!ReadHex4(low)) return false;
                    if (low >= 0xDC00 && low <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else {
                        pos_ = save;  // not a pair: the high one is lone, the next escape is read on its own
                    }
                }
                if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
                if (out) AppendUtf8(*out, cp);
                continue;
            }
            default:
                return false;
            }
            if (out) *out += plain;
        }
        return false;
    }

    bool SkipNumber() {
        Take('-');
        if (Take('0')) {
        } else if (Peek() >= '1' && Peek() <= '9') {
            while (Peek() >= '0' && Peek() <= '9') ++pos_;
        } else {
            return false;
        }
        if (Take('.')) {
            if (!(Peek() >= '0' && Peek() <= '9')) return false;
            while (Peek() >= '0' && Peek() <= '9') ++pos_;
        }
        if (Peek() == 'e' || Peek() == 'E') {
            ++pos_;
            if (Peek() == '+' || Peek() == '-') ++pos_;
            if (!(Peek() >= '0' && Peek() <= '9')) return false;
            while (Peek() >= '0' && Peek() <= '9') ++pos_;
        }
        return true;
    }

    bool SkipWord(std::string_view word) {
        if (text_.substr(pos_, word.size()) != word) return false;
        pos_ += word.size();
        return true;
    }

    bool SkipValue(int depth) {
        if (depth > kMaxJsonDepth) return false;
        switch (Peek()) {
        case '"': return ReadString(nullptr);
        case '{': {
            ++pos_;
            SkipSpace();
            if (Take('}')) return true;
            for (;;) {
                SkipSpace();
                if (!ReadString(nullptr)) return false;
                SkipSpace();
                if (!Take(':')) return false;
                SkipSpace();
                if (!SkipValue(depth + 1)) return false;
                SkipSpace();
                if (Take('}')) return true;
                if (!Take(',')) return false;
            }
        }
        case '[': {
            ++pos_;
            SkipSpace();
            if (Take(']')) return true;
            for (;;) {
                SkipSpace();
                if (!SkipValue(depth + 1)) return false;
                SkipSpace();
                if (Take(']')) return true;
                if (!Take(',')) return false;
            }
        }
        case 't': return SkipWord("true");
        case 'f': return SkipWord("false");
        case 'n': return SkipWord("null");
        default: return SkipNumber();
        }
    }

    std::string_view text_;
    size_t pos_ = 0;
};

}  // namespace Detail

// The "t" of one launcher line (see JsonReader::TopLevelType); nullopt = not a message, ignore it.
inline std::optional<std::string> MessageType(std::string_view line) {
    return Detail::JsonReader(line).TopLevelType();
}

enum class Inbound { Quiet, List, Peek, Unknown, Invalid };

inline Inbound Classify(std::string_view line) {
    const auto type = MessageType(line);
    if (!type) return Inbound::Invalid;
    if (*type == "quiet") return Inbound::Quiet;
    if (*type == "list") return Inbound::List;
    if (*type == "peek") return Inbound::Peek;
    return Inbound::Unknown;
}

// ---- RL_SESSION -------------------------------------------------------------------------------------------------

enum class AddressRules {
    WindowsPipe,  // a local named pipe: \\.\pipe\<name> or a bare <name>
    UnixSocket,   // an absolute AF_UNIX socket path
};

struct SessionAddress {
    enum class Kind { None, Valid, Refused } kind = Kind::None;
    std::string path;  // Valid: what to open (Windows: always \\.\pipe\<name>)
    const char* why = "";  // Refused: a reason for the log, without the address itself (it may hold a user path)
};

namespace Detail {
inline bool IsPipeNameChar(char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' ||
           ch == '_' || ch == '.';
}
inline bool StartsWithNoCase(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        char a = text[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}
}  // namespace Detail

// Checks RL_SESSION before anything is opened. Windows: only a pipe on this machine. "\\host\pipe\x" (or any other
// "\\..." or "//..." form) is refused: opening it makes an SMB connection to that host, which sends the user's
// credentials. The pipe name itself is limited to letters, digits, '-', '_' and '.', starting with a letter or digit,
// so path tricks (\\.\pipe\..\UNC\host\...) can't turn it into anything else. Unix: an absolute path that fits
// sockaddr_un (sunPathSize = sizeof(sockaddr_un::sun_path)) with no control characters. The Android "tcp:<port>:<key>"
// form is refused everywhere.
inline SessionAddress ParseSessionAddress(std::string_view value, AddressRules rules, size_t sunPathSize = 108) {
    SessionAddress result;
    if (value.empty()) return result;
    result.kind = SessionAddress::Kind::Refused;
    if (rules == AddressRules::WindowsPipe) {
        static constexpr std::string_view kLocalPipe = "\\\\.\\pipe\\";
        std::string_view name = value;
        if (Detail::StartsWithNoCase(value, kLocalPipe)) {
            name = value.substr(kLocalPipe.size());
        } else if (value.size() >= 2 && (value[0] == '\\' || value[0] == '/') && (value[1] == '\\' || value[1] == '/')) {
            result.why = "not a pipe on this computer";
            return result;
        }
        if (name.empty() || name.size() > 200) {
            result.why = "pipe name empty or too long";
            return result;
        }
        for (const char ch : name) {
            if (!Detail::IsPipeNameChar(ch)) {
                result.why = "pipe name has characters other than letters, digits, '-', '_' and '.'";
                return result;
            }
        }
        if (name.front() == '.' || name.front() == '-') {
            result.why = "pipe name must start with a letter or digit";
            return result;
        }
        result.kind = SessionAddress::Kind::Valid;
        result.path = std::string(kLocalPipe) + std::string(name);
        return result;
    }
    if (value.front() != '/') {
        result.why = "not an absolute socket path";
        return result;
    }
    if (value.size() >= sunPathSize) {
        result.why = "socket path too long";
        return result;
    }
    for (const char ch : value) {
        if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7F) {
            result.why = "socket path has control characters";
            return result;
        }
    }
    result.kind = SessionAddress::Kind::Valid;
    result.path = std::string(value);
    return result;
}

}  // namespace LauncherChannel::Protocol
