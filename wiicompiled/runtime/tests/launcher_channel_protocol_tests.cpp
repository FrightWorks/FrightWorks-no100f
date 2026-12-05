// launcher_channel_protocol.h: the lines the game sends, the reading of the launcher's lines, and RL_SESSION checks.

#include "launcher_channel_protocol.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace LauncherChannel::Protocol;

static int g_checks = 0;

static void Require(bool condition, const std::string& message) {
    ++g_checks;
    if (!condition) throw std::runtime_error(message);
}

static void Expect(const std::string& got, const std::string& want, const std::string& what) {
    Require(got == want, what + ":\n  got  " + got + "\n  want " + want);
}

static void TestLines() {
    HelloInfo hello;
    hello.sdk = "frightworks/1";
    hello.console = "gc";
    hello.game = "frightworks-no100f";
    hello.version = "1.4.0";
    Expect(HelloLine(hello),
           "{\"t\":\"hello\",\"sdk\":\"frightworks/1\",\"console\":\"gc\",\"memory\":0,\"game\":\"frightworks-no100f\","
           "\"version\":\"1.4.0\"}\n",
           "hello");
    hello.game.clear();
    hello.version.clear();
    hello.memory = 24u << 20;
    Expect(HelloLine(hello), "{\"t\":\"hello\",\"sdk\":\"frightworks/1\",\"console\":\"gc\",\"memory\":25165824}\n",
           "hello without the optional fields");

    Expect(EventLine("beat_the_creeper", 123456), "{\"t\":\"event\",\"name\":\"beat_the_creeper\",\"frame\":123456}\n",
           "event");
    Expect(EventLine("big", UINT64_MAX), "{\"t\":\"event\",\"name\":\"big\",\"frame\":18446744073709551615}\n",
           "event at the largest frame");
    Expect(SaveLoadedLine(0), "{\"t\":\"save_loaded\",\"frame\":0}\n", "save_loaded");
    Expect(CasualLine("dev menu"), "{\"t\":\"casual\",\"reason\":\"dev menu\"}\n", "casual");
    Expect(PresenceLine("Hedge Maze | 30%"), "{\"t\":\"presence\",\"text\":\"Hedge Maze | 30%\"}\n", "presence");
    Expect(PresenceLine(""), "{\"t\":\"presence\",\"text\":\"\"}\n", "empty presence");

    // A line never holds a raw newline, quote or backslash, whatever the game hands over.
    Expect(EventLine("a\"b\\c\nd\r\x01", 1),
           "{\"t\":\"event\",\"name\":\"a\\\"b\\\\c\\nd\\r\\u0001\",\"frame\":1}\n", "escaping");
    const std::string escaped = EventLine("x\ny\"z", 1);
    Require(escaped.find('\n') == escaped.size() - 1, "one newline, at the end");
    Require(MessageType(escaped.substr(0, escaped.size() - 1)) == std::string("event"),
            "an escaped line reads back as one JSON object");
}

static void TestUtf8() {
    Expect(SanitizeUtf8("plain"), "plain", "ascii kept");
    Expect(SanitizeUtf8("caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x91\xBB"), "caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x91\xBB",
           "valid multi-byte kept");
    const std::string bad = "\xEF\xBF\xBD";
    Expect(SanitizeUtf8("a\xE9z"), "a" + bad + "z", "Latin-1 byte replaced");
    Expect(SanitizeUtf8("\xC0\xAF"), bad + bad, "overlong two-byte replaced");
    Expect(SanitizeUtf8("\xE0\x80\xAF"), bad + bad + bad, "overlong three-byte replaced");
    Expect(SanitizeUtf8("\xED\xA0\x80"), bad + bad + bad, "surrogate replaced");
    Expect(SanitizeUtf8("\xF4\x90\x80\x80"), bad + bad + bad + bad, "past U+10FFFF replaced");
    Expect(SanitizeUtf8("x\xE2\x82"), "x" + bad + bad, "cut-off sequence at the end replaced");
    Expect(SanitizeUtf8(std::string("a\0b", 3)), std::string("a\0b", 3), "NUL is valid UTF-8 (escaped later)");
    Expect(EventLine(std::string("a\0b", 3), 2), "{\"t\":\"event\",\"name\":\"a\\u0000b\",\"frame\":2}\n",
           "NUL escaped");

    // Presence is cut to kMaxPresenceBytes without splitting a character.
    std::string longText(kMaxPresenceBytes - 1, 'a');
    longText += "\xC3\xA9tail";
    const std::string line = PresenceLine(longText);
    Expect(line, "{\"t\":\"presence\",\"text\":\"" + std::string(kMaxPresenceBytes - 1, 'a') + "\"}\n",
           "presence cut before a two-byte character");
    Expect(TruncateUtf8("abc", 3), "abc", "no cut at the limit");
    Expect(TruncateUtf8("ab\xE2\x82\xAC", 4), "ab", "cut before a three-byte character");
}

static void TestMessageType() {
    Require(Classify("{\"t\":\"quiet\"}") == Inbound::Quiet, "quiet");
    Require(Classify("  { \"t\" : \"quiet\" }  ") == Inbound::Quiet, "quiet with spaces");
    Require(Classify("{\"t\":\"quiet\"}\r") == Inbound::Quiet, "quiet with a stray CR");
    Require(Classify("{\"\\u0074\":\"quiet\"}") == Inbound::Quiet, "escaped key");
    Require(Classify("{\"t\":\"qu\\u0069et\"}") == Inbound::Quiet, "escaped value");
    Require(Classify("{\"t\":\"list\",\"achievements\":[{\"id\":1,\"trigger\":\"0xH0019=2\",\"t\":3}],"
                     "\"unlocked\":[1,2],\"leaderboards\":[],\"rich_presence\":\"Display:\\nHi\"}") == Inbound::List,
            "list with nested \"t\" keys that aren't the type");
    Require(Classify("{\"seq\":7,\"address\":2147483648,\"size\":256,\"t\":\"peek\"}") == Inbound::Peek,
            "peek, t last");
    Require(Classify("{\"t\":\"future_thing\",\"x\":{\"y\":[true,false,null,-0.5e+3,0,1E2]}}") == Inbound::Unknown,
            "unknown type");
    Require(Classify("{\"t\":\"\"}") == Inbound::Unknown, "empty type is unknown");
    Require(Classify("{\"t\":\"\\ud83d\\udc7b\"}") == Inbound::Unknown, "surrogate pair decodes");
    Require(MessageType("{\"t\":\"\\ud83d\\udc7b\"}") == std::string("\xF0\x9F\x91\xBB"), "surrogate pair value");
    Require(MessageType("{\"t\":\"\\ud83dx\"}") == std::string("\xEF\xBF\xBDx"), "lone surrogate value");

    const std::vector<std::string> invalid = {
        "",
        "   ",
        "quiet",
        "[]",
        "\"quiet\"",
        "{}",
        "{\"type\":\"quiet\"}",
        "{\"t\":1}",
        "{\"t\":null}",
        "{\"t\":[\"quiet\"]}",
        "{\"t\":\"quiet\"",
        "{\"t\":\"quiet\"} {}",
        "{\"t\":\"quiet\"}x",
        "{\"t\":\"quiet\",}",
        "{\"t\":\"quiet\" \"x\":1}",
        "{t:\"quiet\"}",
        "{'t':'quiet'}",
        "{\"t\":\"quiet\",\"t\":\"list\"}",
        "{\"t\":\"qu\nit\"}",
        "{\"t\":\"q\\xuiet\"}",
        "{\"t\":\"q\\u00\"}",
        "{\"t\":\"quiet\",\"n\":01}",
        "{\"t\":\"quiet\",\"n\":1.}",
        "{\"t\":\"quiet\",\"n\":-}",
        "{\"t\":\"quiet\",\"n\":1e}",
        "{\"t\":\"quiet\",\"n\":tru}",
        "{\"t\":\"quiet\",\"n\":[1,]}",
        "{\"t\":\"quiet\",\"n\":{\"a\"}}",
        std::string("{\"t\":\"quiet\"\0}", 14),
    };
    for (const std::string& line : invalid) {
        Require(Classify(line) == Inbound::Invalid, "invalid line read as a message: " + line);
    }

    // Deep nesting: refused past kMaxJsonDepth, no stack overflow even at a megabyte of '['.
    std::string nested = "{\"t\":\"quiet\",\"n\":";
    for (int i = 0; i < kMaxJsonDepth - 1; ++i) nested += '[';
    for (int i = 0; i < kMaxJsonDepth - 1; ++i) nested += ']';
    Require(Classify(nested + "}") == Inbound::Quiet, "nesting at the limit");
    std::string tooDeep = "{\"t\":\"quiet\",\"n\":" + std::string(kMaxJsonDepth + 1, '[') +
                          std::string(kMaxJsonDepth + 1, ']') + "}";
    Require(Classify(tooDeep) == Inbound::Invalid, "nesting past the limit");
    Require(Classify("{\"n\":" + std::string(1 << 20, '[')) == Inbound::Invalid, "a megabyte of '['");
}

static void TestLineSplitter() {
    std::vector<std::string> lines;
    const auto collect = [&](std::string_view line) { lines.emplace_back(line); };

    LineSplitter splitter(16);
    const std::string stream = "{\"t\":\"quiet\"}\n\r\nab\r\n";
    for (const char ch : stream) splitter.Feed(&ch, 1, collect);  // one byte at a time
    Require(lines == std::vector<std::string>{"{\"t\":\"quiet\"}", "", "ab"}, "lines split across reads, CR taken off");

    lines.clear();
    const std::string chunk = "0123456789abcdef\n0123456789abcdefX\nnext\npart";
    splitter.Feed(chunk.data(), chunk.size(), collect);
    Require(lines == std::vector<std::string>{"0123456789abcdef", "next"}, "line at the cap kept, one over dropped");
    Require(splitter.dropped() == 1, "one line dropped");
    splitter.Feed("ial\n", 4, collect);
    Require(lines.back() == "partial", "part line finished by the next read");

    // An overlong line spread over many reads is dropped up to its newline, and only counted once.
    lines.clear();
    for (int i = 0; i < 10; ++i) splitter.Feed("xxxxxxxxxx", 10, collect);
    Require(lines.empty() && splitter.dropped() == 2, "overlong line not delivered while it lasts");
    splitter.Feed("yyy\nok\n", 7, collect);
    Require(lines == std::vector<std::string>{"ok"}, "reading goes on after an overlong line");

    lines.clear();
    splitter.Feed("half", 4, collect);
    splitter.Reset();
    splitter.Feed("new\n", 4, collect);
    Require(lines == std::vector<std::string>{"new"}, "Reset forgets a part line");

    LineSplitter big;
    lines.clear();
    std::string huge(kMaxInboundLine + 1, 'x');
    huge += "\n{\"t\":\"quiet\"}\n";
    big.Feed(huge.data(), huge.size(), collect);
    Require(lines.size() == 1 && Classify(lines[0]) == Inbound::Quiet && big.dropped() == 1,
            "a line over 1 MiB is skipped, the next one read");
}

static void TestAddresses() {
    using Kind = SessionAddress::Kind;
    const auto pipe = [](std::string_view value) { return ParseSessionAddress(value, AddressRules::WindowsPipe); };
    const auto unix = [](std::string_view value) { return ParseSessionAddress(value, AddressRules::UnixSocket, 108); };

    Require(pipe("").kind == Kind::None, "unset = no launcher");
    Require(unix("").kind == Kind::None, "unset = no launcher (unix)");

    auto valid = pipe("\\\\.\\pipe\\RecompLauncher-0a1b2c3d");
    Require(valid.kind == Kind::Valid && valid.path == "\\\\.\\pipe\\RecompLauncher-0a1b2c3d", "full pipe path");
    valid = pipe("\\\\.\\PIPE\\RecompLauncher-x");
    Require(valid.kind == Kind::Valid && valid.path == "\\\\.\\pipe\\RecompLauncher-x", "prefix in any case");
    valid = pipe("RecompLauncher-session_1.2");
    Require(valid.kind == Kind::Valid && valid.path == "\\\\.\\pipe\\RecompLauncher-session_1.2", "bare name");

    const std::vector<std::string> refusedPipes = {
        "\\\\server\\pipe\\RecompLauncher-x",   // SMB to another machine
        "\\\\SERVER\\PIPE\\x",
        "//server/pipe/x",
        "\\/server\\pipe\\x",
        "//./pipe/x",
        "\\\\.\\pipe/x",
        "\\\\?\\pipe\\x",
        "\\\\.\\pipe\\..\\..\\UNC\\server\\share",  // normalises to a UNC path
        "\\\\.\\pipe\\a\\b",
        "\\\\.\\pipe\\",
        "\\\\.\\pipe\\..",
        "\\\\.\\pipe\\.x",
        "\\\\.\\globalroot\\device\\x",
        "\\\\.\\C:",
        "\\pipe\\x",
        "C:\\Users\\x\\pipe",
        "..\\x",
        "..",
        "-x",
        "a b",
        "a:b",
        "tcp:5555:secret",
        "/tmp/rl.sock",
        "name\x01",
        "n\xC3\xA9",
        std::string(201, 'a'),
    };
    for (const std::string& value : refusedPipes) {
        const auto address = pipe(value);
        Require(address.kind == Kind::Refused && address.path.empty() && *address.why != '\0',
                "pipe address not refused: " + value);
    }
    Require(pipe(std::string(200, 'a')).kind == Kind::Valid, "200-character name");

    valid = unix("/run/user/1000/RecompLauncher-abc.sock");
    Require(valid.kind == Kind::Valid && valid.path == "/run/user/1000/RecompLauncher-abc.sock", "socket path");
    Require(unix("/" + std::string(106, 'a')).kind == Kind::Valid, "107 bytes fits sun_path[108]");
    const std::vector<std::string> refusedSockets = {
        "rl.sock", "./rl.sock", "~/rl.sock", "tcp:5555:secret", "\\\\.\\pipe\\x", "/" + std::string(107, 'a'),
        "/tmp/a\nb", "/tmp/a\x7f", std::string("/tmp/a\0b", 8),
    };
    for (const std::string& value : refusedSockets) {
        Require(unix(value).kind == Kind::Refused, "socket address not refused: " + value);
    }
    Require(ParseSessionAddress("/" + std::string(102, 'a'), AddressRules::UnixSocket, 104).kind == Kind::Valid &&
                ParseSessionAddress("/" + std::string(103, 'a'), AddressRules::UnixSocket, 104).kind == Kind::Refused,
            "macOS sun_path[104]");
}

int main() {
    try {
        TestLines();
        TestUtf8();
        TestMessageType();
        TestLineSplitter();
        TestAddresses();
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "launcher_channel_protocol_tests: ok (" << g_checks << " checks)\n";
    return 0;
}
