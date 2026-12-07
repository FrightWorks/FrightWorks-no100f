#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace DiscordPresence::Ipc {

constexpr uint32_t kFrame = 1;
constexpr uint32_t kClose = 2;
constexpr uint32_t kPing = 3;
constexpr uint32_t kPong = 4;
constexpr uint32_t kMaxPayload = 1024 * 1024;

struct Frame {
    uint32_t opcode = 0;
    std::string payload;
};

enum class DecodeResult { Incomplete, Complete, Invalid };

inline DecodeResult TakeFrame(std::string& bytes, Frame& frame) {
    if (bytes.size() < 8) return DecodeResult::Incomplete;
    uint32_t opcode = 0, length = 0;
    for (size_t i = 0; i < 4; ++i) {
        opcode |= static_cast<uint32_t>(static_cast<uint8_t>(bytes[i])) << (8 * i);
        length |= static_cast<uint32_t>(static_cast<uint8_t>(bytes[i + 4])) << (8 * i);
    }
    if (length > kMaxPayload) return DecodeResult::Invalid;
    if (bytes.size() - 8 < length) return DecodeResult::Incomplete;
    frame.opcode = opcode;
    frame.payload.assign(bytes.data() + 8, length);
    bytes.erase(0, 8 + length);
    return DecodeResult::Complete;
}

inline bool HasEvent(std::string_view json, std::string_view event) {
    const auto key = json.find("\"evt\"");
    if (key == std::string_view::npos) return false;
    size_t i = key + 5;
    const auto skipSpace = [&] {
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\n' || json[i] == '\r')) ++i;
    };
    skipSpace();
    if (i == json.size() || json[i++] != ':') return false;
    skipSpace();
    return i < json.size() && json[i++] == '"' && json.substr(i, event.size()) == event &&
           i + event.size() < json.size() && json[i + event.size()] == '"';
}

} // namespace DiscordPresence::Ipc
