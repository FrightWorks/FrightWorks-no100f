// What the game sends RecompLauncher (no100f_recomplauncher.h), and the list file RecompLauncher hosts
// (recomplauncher-achievements.json at the repo root) against the achievement catalog.
#include "no100f_achievements.h"
#include "no100f_discord_status.h"
#include "no100f_recomplauncher.h"

#include <cctype>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

// ---- A small JSON reader, enough for the list file -----------------------------------------------------------------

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
            default: Require(false, "escape the list file doesn't need");  // \u: the list is plain ASCII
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

const Value& Member(const Value& object, const std::string& key, Value::Kind kind) {
    Require(object.kind == Value::Kind::Object, "not an object where " + key + " is looked for");
    const Value* v = object.Find(key);
    Require(v != nullptr, "missing " + key);
    Require(v->kind == kind, "wrong type for " + key);
    return *v;
}

// ---- The relay --------------------------------------------------------------------------------------------------

struct Recorder {
    std::vector<std::string> lines;
    void Event(std::string_view name, uint64_t frame) {
        lines.push_back("event " + std::string(name) + " " + std::to_string(frame));
    }
    void SaveLoaded(uint64_t frame) { lines.push_back("save_loaded " + std::to_string(frame)); }
    void Casual(std::string_view reason) { lines.push_back("casual " + std::string(reason)); }
    void Presence(std::string_view text) { lines.push_back("presence " + std::string(text)); }
};

std::string Joined(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& line : lines) out += line + "\n";
    return out;
}

void RelayTests() {
    using no100f_recomplauncher::Relay;
    using Run = Relay<Recorder>::Run;
    const Run kClean{};
    const Run kDevTools{true, true, false};
    const Run kMarkedSave{false, true, false};
    const Run kNetplay{false, false, true};
    {
        // Netplay (human's call, 2026-12-05): casual once, from the first netplay frame on; events still go (the
        // launcher keeps them as Casual), save_loaded too.
        Recorder r;
        Relay<Recorder> relay(r);
        relay.Frame(kClean);
        relay.Achievement("powerup-map");
        relay.Frame(kNetplay);
        relay.Achievement("powerup-shovel");
        relay.SaveRead();
        relay.Frame(kNetplay);
        relay.ProgressScan();
        relay.Achievement("powerup-springs");
        relay.Frame(kClean);  // the session ended: the run stays casual, nothing sent again
        relay.Frame(kNetplay);
        relay.Achievement("boss-black-knight");
        Require(Joined(r.lines) ==
                    "event powerup-map 1\n"
                    "casual netplay\n"
                    "event powerup-shovel 2\n"
                    "save_loaded 3\n"
                    "event powerup-springs 3\n"
                    "event boss-black-knight 5\n",
                "netplay: casual once, events still sent:\n" + Joined(r.lines));
        // Netplay with Developer tools: both reasons, no events.
        Recorder both;
        Relay<Recorder> relay2(both);
        relay2.Frame(Run{true, true, true});
        relay2.Achievement("powerup-map");
        Require(Joined(both.lines) == "casual dev_tools\ncasual netplay\n",
                "netplay with Developer tools: both reasons, no events:\n" + Joined(both.lines));
    }
    {
        // A clean run: a save read from the card; save_loaded waits for the first progress scan (the level's intro can
        // take longer than RecompLauncher's 10 s window), then the save's earlier progress follows at once.
        Recorder r;
        Relay<Recorder> relay(r);
        relay.Frame(kClean);
        relay.SaveRead();
        relay.Frame(kClean);
        for (int i = 0; i < 900; ++i) relay.Frame(kClean);  // 15 s of intro: scans wait for player control
        Require(r.lines.empty(), "nothing sent between the card read and the first scan");
        relay.ProgressScan();
        relay.Achievement("powerup-map");
        relay.Achievement("powerup-shovel");
        relay.Frame(kClean);
        relay.ProgressScan();
        relay.Frame(kClean);
        relay.Achievement("boss-black-knight");
        Require(Joined(r.lines) ==
                    "save_loaded 902\n"
                    "event powerup-map 902\n"
                    "event powerup-shovel 902\n"
                    "event boss-black-knight 904\n",
                "clean run: save_loaded right before the first scan's events:\n" + Joined(r.lines));
        // A second load: save_loaded again before its first scan; the same achievements may be sent again.
        relay.SaveRead();
        relay.Frame(kClean);
        relay.ProgressScan();
        relay.Achievement("powerup-map");
        Require(r.lines.size() == 6 && r.lines[4] == "save_loaded 905" && r.lines[5] == "event powerup-map 905",
                "each load sends save_loaded, then the save's achievements again");
        // Two reads before a scan (back out of one load, take another): one save_loaded.
        relay.SaveRead();
        relay.SaveRead();
        relay.ProgressScan();
        relay.ProgressScan();
        Require(r.lines.size() == 7 && r.lines[6] == "save_loaded 905", "one save_loaded per scan after reads");
        Require(relay.FrameCount() == 905, "one frame per retrace");
    }
    {
        // Developer tools on for the run: one casual, no events.
        Recorder r;
        Relay<Recorder> relay(r);
        relay.Frame(kDevTools);
        relay.Achievement("powerup-map");
        relay.SaveRead();
        relay.Frame(kDevTools);
        relay.ProgressScan();
        relay.Frame(kDevTools);
        relay.Achievement("all-snacks");
        Require(Joined(r.lines) == "casual dev_tools\nsave_loaded 2\n",
                "Developer tools: casual dev_tools once, no events:\n" + Joined(r.lines));
    }
    {
        // A save marked by Developer tools loaded into a clean run: save_loaded, its own casual reason, no more events.
        Recorder r;
        Relay<Recorder> relay(r);
        relay.Frame(kClean);
        relay.Achievement("powerup-map");
        relay.SaveRead();
        relay.Frame(kMarkedSave);
        relay.ProgressScan();
        relay.Achievement("powerup-shovel");
        relay.SaveRead();
        relay.Frame(kMarkedSave);
        relay.ProgressScan();
        Require(Joined(r.lines) ==
                    "event powerup-map 1\n"
                    "casual dev_tools_save\n"
                    "save_loaded 2\n"
                    "save_loaded 3\n",
                "marked save: casual dev_tools_save once, nothing unlocks after it:\n" + Joined(r.lines));
    }
    {
        // A loaded save that already has progress is not casual: only Developer tools make a run casual.
        Recorder r;
        Relay<Recorder> relay(r);
        relay.SaveRead();
        for (int i = 0; i < 10; ++i) {
            relay.Frame(kClean);
            relay.ProgressScan();
        }
        for (const auto& line : r.lines) Require(line.rfind("casual", 0) != 0, "no casual for a save with progress");
    }
    {
        // Presence: only on change, never empty; sampled once every 60 frames.
        Recorder r;
        Relay<Recorder> relay(r);
        int due = 0;
        for (int i = 0; i < 180; ++i) {
            relay.Frame(kClean);
            due += relay.PresenceDue();
        }
        Require(due == 3, "presence sampled once a second at 60 Hz");
        relay.Presence("");
        relay.Presence("In the main menu");
        relay.Presence("In the main menu");
        relay.Presence("At the Mystery Machine | 30% complete | 1,240 Snacks");
        Require(Joined(r.lines) ==
                    "presence In the main menu\n"
                    "presence At the Mystery Machine | 30% complete | 1,240 Snacks\n",
                "presence only when it changes:\n" + Joined(r.lines));
    }
    {
        namespace ds = no100f_discord_status;
        Require(ds::OneLine({}).empty(), "no status: no presence");
        Require(ds::OneLine({"In the main menu", ""}) == "In the main menu", "details alone");
        Require(ds::OneLine({"On Edge in the Hedge!", "Paused | 30% complete"}) ==
                    "On Edge in the Hedge! | Paused | 30% complete",
                "details and state on one line");
    }
}

// ---- The list file ----------------------------------------------------------------------------------------------

void ListTests(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.good(), "can't open " + path);
    std::stringstream buffer;
    buffer << file.rdbuf();
    const Value list = Reader(buffer.str()).Document();

    Require(Member(list, "format", Value::Kind::Number).number == 1, "format 1");
    Require(Member(list, "game", Value::Kind::String).text == no100f_recomplauncher::kGameId,
            "the list's game is the id the game sends in hello");
    Require(Member(list, "source", Value::Kind::String).text == "events", "an events list");
    Member(list, "console", Value::Kind::String);
    Member(list, "versions", Value::Kind::String);
    const Value& achievements = Member(list, "achievements", Value::Kind::Array);

    using no100f_achievements::kCount;
    using no100f_achievements::kEntries;
    Require(achievements.items.size() == kCount, "one list entry per catalog achievement");
    std::set<double> ids;
    std::set<std::string> events;
    int wins = 0;
    for (size_t i = 0; i < achievements.items.size(); ++i) {
        const Value& a = achievements.items[i];
        const std::string at = " (entry " + std::to_string(i + 1) + ")";
        const double id = Member(a, "id", Value::Kind::Number).number;
        Require(id >= 1 && id == static_cast<double>(static_cast<long long>(id)), "whole positive ids" + at);
        Require(ids.insert(id).second, "unique ids" + at);
        const std::string& event = Member(a, "event", Value::Kind::String).text;
        Require(events.insert(event).second, "unique events" + at);
        Require(event == kEntries[i].id, "event " + event + " is catalog id " + kEntries[i].id + at);
        Require(Member(a, "title", Value::Kind::String).text == kEntries[i].label, "title is the catalog's" + at);
        Require(Member(a, "description", Value::Kind::String).text == kEntries[i].description,
                "description is the catalog's" + at);
        const double points = Member(a, "points", Value::Kind::Number).number;
        Require(points == 5 || points == 10 || points == 25 || points == 50, "points are 5, 10, 25 or 50" + at);
        if (const Value* type = a.Find("type")) {
            Require(type->kind == Value::Kind::String &&
                        (type->text == "progression" || type->text == "win" || type->text == "missable"),
                    "type is progression, win or missable" + at);
            wins += type->text == "win";
        }
        Require(!a.Find("trigger"), "an events list has no memory triggers" + at);
    }
    Require(wins >= 1, "Beaten needs at least one win");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "usage: no100f_recomplauncher_tests <recomplauncher-achievements.json>");
        RelayTests();
        ListTests(argv[1]);
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
    std::cout << "no100f_recomplauncher_tests: ok\n";
    return 0;
}
