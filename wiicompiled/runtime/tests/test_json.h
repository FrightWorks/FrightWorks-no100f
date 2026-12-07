#pragma once

// A small JSON reader for the tests that check a JSON file of the repo (RecompLauncher's achievement list, its settings
// screen) against the game's own tables. Enough for those files: plain ASCII, no \u escapes.
#include <cctype>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace TestJson {

inline void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Value {
    enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
    bool boolean = false;
    double number = 0;
    std::string text;
    std::vector<Value> items;
    std::vector<std::pair<std::string, Value>> members;

    const Value* Find(const std::string& key) const {
        const Value* found = nullptr;
        for (const auto& [name, value] : members)
            if (name == key) {
                Require(!found, "duplicate key " + key);
                found = &value;
            }
        return found;
    }
};

class Reader {
public:
    explicit Reader(std::string text) : s_(std::move(text)) {}

    Value Document() {
        Value v = Parse(0);
        Space();
        Require(at_ == s_.size(), "text after the JSON value");
        return v;
    }

private:
    void Space() {
        while (at_ < s_.size() && (s_[at_] == ' ' || s_[at_] == '\n' || s_[at_] == '\r' || s_[at_] == '\t')) ++at_;
    }
    char Peek() {
        Space();
        Require(at_ < s_.size(), "unexpected end of the JSON");
        return s_[at_];
    }
    void Expect(char c) {
        Require(Peek() == c, std::string("expected '") + c + "' at byte " + std::to_string(at_));
        ++at_;
    }
    bool Word(const char* word) {
        const std::string w(word);
        if (s_.compare(at_, w.size(), w) != 0) return false;
        at_ += w.size();
        return true;
    }
    std::string String() {
        Expect('"');
        std::string out;
        while (true) {
            Require(at_ < s_.size(), "unterminated string");
            const char c = s_[at_++];
            if (c == '"') return out;
            Require(static_cast<unsigned char>(c) >= 0x20, "control character in a string");
            if (c != '\\') {
                out += c;
                continue;
            }
            Require(at_ < s_.size(), "unterminated escape");
            const char e = s_[at_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            default: Require(false, "escape these files don't need");  // \u: they are plain ASCII
            }
        }
    }
    Value Parse(int depth) {
        Require(depth < 32, "JSON nested too deep");
        Value v;
        const char c = Peek();
        if (c == '{') {
            v.kind = Value::Kind::Object;
            ++at_;
            if (Peek() == '}') { ++at_; return v; }
            while (true) {
                std::string key = String();
                Expect(':');
                v.members.emplace_back(std::move(key), Parse(depth + 1));
                if (Peek() == ',') { ++at_; continue; }
                Expect('}');
                return v;
            }
        }
        if (c == '[') {
            v.kind = Value::Kind::Array;
            ++at_;
            if (Peek() == ']') { ++at_; return v; }
            while (true) {
                v.items.push_back(Parse(depth + 1));
                if (Peek() == ',') { ++at_; continue; }
                Expect(']');
                return v;
            }
        }
        if (c == '"') {
            v.kind = Value::Kind::String;
            v.text = String();
            return v;
        }
        if (Word("true")) { v.kind = Value::Kind::Bool; v.boolean = true; return v; }
        if (Word("false")) { v.kind = Value::Kind::Bool; return v; }
        if (Word("null")) return v;
        const size_t start = at_;
        if (s_[at_] == '-') ++at_;
        while (at_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[at_])) || s_[at_] == '.' ||
                                   s_[at_] == 'e' || s_[at_] == 'E' || s_[at_] == '+' || s_[at_] == '-'))
            ++at_;
        Require(at_ > start, "not a JSON value at byte " + std::to_string(start));
        v.kind = Value::Kind::Number;
        v.number = std::stod(s_.substr(start, at_ - start));
        return v;
    }

    std::string s_;
    size_t at_ = 0;
};

inline const Value& Member(const Value& object, const std::string& key, Value::Kind kind) {
    Require(object.kind == Value::Kind::Object, "not an object where " + key + " is looked for");
    const Value* v = object.Find(key);
    Require(v != nullptr, "missing " + key);
    Require(v->kind == kind, "wrong type for " + key);
    return *v;
}

} // namespace TestJson
