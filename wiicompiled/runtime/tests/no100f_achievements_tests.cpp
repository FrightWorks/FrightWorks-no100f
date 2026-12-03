#include "no100f_achievements.h"

#include <atomic>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace no100f_achievements;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "scratch directory required");
        const std::filesystem::path root = std::filesystem::path(argv[1]) / "achievement-markers";
        std::error_code ec;
        Require(ReadMarker(root, "Map", ec) == Marker::Locked && !ec, "first run is locked");
        Require(Unlock(root, "Map", ec), "first unlock");
        Require(Unlock(root, "Map", ec), "repeat unlock");
        Require(ReadMarker(root, "Map", ec) == Marker::Unlocked, "unlock is persistent");
        std::atomic<bool> concurrentOk{true};
        std::vector<std::thread> writers;
        for (int i = 0; i < 8; ++i) {
            writers.emplace_back([&] {
                std::error_code writeError;
                if (!Unlock(root, "Spring", writeError)) concurrentOk = false;
            });
        }
        for (auto& writer : writers) writer.join();
        Require(concurrentOk && ReadMarker(root, "Spring", ec) == Marker::Unlocked, "simultaneous unlocks");
        {
            std::ofstream invalid(root / "all-snacks");
            invalid << "not a marker";
        }
        Require(ReadMarker(root, "all-snacks", ec) == Marker::Error, "malformed marker is not unlocked");
        Require(!Unlock(root, "all-snacks", ec), "malformed marker is not overwritten");

        std::set<std::string> ids;
        for (const auto& entry : kEntries) Require(ids.insert(entry.id).second, "unique catalog IDs");
        for (const auto& power : no100f_devmenu::kPowerupList)
            if (!power.unused) Require(ids.count(power.key) == 1, "every obtainable power-up has an achievement");
        std::map<uint32_t, uint32_t> memory;
        auto read = [&](uint32_t address, uint32_t& value) {
            auto it = memory.find(address);
            if (it == memory.end()) return false;
            value = it->second;
            return true;
        };
        std::set<std::string> awarded;
        auto grant = [&](const char* id) { awarded.insert(id); };
        Observe(read, grant);
        Require(awarded.empty(), "missing memory does not unlock");
        memory[no100f_progress::kProgressFlags] = (1u << 9) | (1u << 7);
        memory[kMapReceived] = 1;
        memory[no100f_progress::kSnacksCollected] = no100f_progress::kSnackTotal - 1;
        memory[no100f_progress::kFinished] = 0;
        for (size_t i = 0; i < no100f_devmenu::kWarpScenes.size(); ++i) {
            const uint32_t at = no100f_devmenu::kWarpTable + static_cast<uint32_t>(i) * 12;
            memory[at] = static_cast<uint32_t>(i);
            memory[at + 4] = i == 0 ? 0 : 1;
            memory[at + 8] = no100f_devmenu::kWarpScenes[i];
        }
        Observe(read, grant);
        Require(awarded == std::set<std::string>{"Map", "Spring"}, "only real collected power-ups");
        memory[no100f_progress::kSnacksCollected] = no100f_progress::kSnackTotal;
        memory[no100f_progress::kFinished] = 1;
        memory[no100f_devmenu::kWarpTable + 4] = 1;
        Observe(read, grant);
        Require(awarded.count("all-snacks") && awarded.count("all-warps") && awarded.count("boss-mastermind"),
                "all snacks, warps and finished game");
        awarded.clear();
        memory[no100f_devmenu::kWarpTable + 8] = 0;
        memory[no100f_progress::kSnacksCollected]++;
        memory[kMapReceived] = 2;
        memory[no100f_progress::kFinished] = 2;
        Observe(read, grant);
        Require(awarded.empty(), "invalid state does not grant achievements");

        std::filesystem::remove(root / "all-snacks", ec);
        Require(!ec, "remove malformed test marker");
        std::filesystem::remove(root / "Map", ec);
        Require(!ec, "remove test marker");
        std::filesystem::remove(root / "Spring", ec);
        Require(!ec, "remove concurrent test marker");
        std::filesystem::remove(root, ec);
        Require(!ec, "remove test directory");
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
    std::cout << "no100f_achievements_tests: ok\n";
}
