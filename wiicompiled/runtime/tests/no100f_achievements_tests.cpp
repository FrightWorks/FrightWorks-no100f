#include "no100f_achievements.h"
#include "no100f_achievement_notifications.h"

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
        {
            std::set<std::string> ids;
            for (const auto& entry : kEntries) ids.insert(entry.id);
            Require(ids.size() == kCount, "catalog ids are unique");
            size_t used = 0;
            for (const auto& power : no100f_devmenu::kPowerupList) {
                if (power.unused) continue;
                ++used;
                const char* id = PowerupAchievement(power.key);
                Require(id && ids.count(id), "every collectable power-up has a catalog achievement");
            }
            Require(used == std::size(kPowerupAchievements), "no achievement for an unused or unknown power-up");
        }
        const std::filesystem::path root = std::filesystem::path(argv[1]) / "achievement-markers";
        std::error_code ec;
        std::filesystem::remove_all(root, ec);  // a failed earlier run can leave markers behind
        {
            const std::filesystem::path saves = std::filesystem::path(argv[1]) / "ineligible-saves";
            std::filesystem::remove_all(saves, ec);
            Require(!SaveMarked(saves, "ScoobyDoo01"), "saves start eligible");
            Require(MarkSave(saves, "ScoobyDoo01", true, ec), "a developer-tools write marks the slot");
            Require(MarkSave(saves, "ScoobyDoo01", true, ec), "marking twice is fine");
            Require(SaveMarked(saves, "ScoobyDoo01") && !SaveMarked(saves, "ScoobyDoo02"), "only that slot is marked");
            Require(MarkSave(saves, "ScoobyDoo01", false, ec) && !SaveMarked(saves, "ScoobyDoo01"),
                    "an eligible write clears the mark");
            Require(MarkSave(saves, "ScoobyDoo02", false, ec), "clearing an unmarked slot is fine");
        }
        Require(SlotNumber("ScoobyDoo00") == 0 && SlotNumber("ScoobyDoo02") == 2 && SlotNumber("ScoobyDoo12") == 12,
                "slot numbers from save file names");
        Require(SlotNumber("ScoobyDoo0") == -1 && SlotNumber("ScoobyDooAB") == -1 && SlotNumber("Other00000") == -1,
                "other files have no slot");
        Require(DescribeMarkedSaves(0).title.empty() && DescribeMarkedSaves(1u << 5).title.empty(),
                "nothing to say without a marked save on the menu");
        {
            const auto one = DescribeMarkedSaves(1u << 0);
            Require(one.title == "Made with Developer tools: top save" &&
                        one.body == "Playing it turns achievements off for the rest of the run.",
                    "one marked save, named by its row");
            Require(DescribeMarkedSaves(0b101).title == "Made with Developer tools: top and bottom saves" &&
                        DescribeMarkedSaves(0b101).body.rfind("Playing one", 0) == 0,
                    "two marked saves");
            Require(DescribeMarkedSaves(0b111).title == "Made with Developer tools: top, middle and bottom saves",
                    "all three rows");
        }
        Require(ReadMarker(root, "Map", ec) == Marker::Locked && !ec, "first run is locked");
        bool created = false;
        Require(Unlock(root, "Map", ec, &created) && created, "first unlock creates a marker");
        Require(Unlock(root, "Map", ec, &created) && !created, "repeat unlock is not a new notification");
        Require(ReadMarker(root, "Map", ec) == Marker::Unlocked, "unlock is persistent");
        std::atomic<bool> concurrentOk{true};
        std::atomic<unsigned> createdCount{0};
        std::vector<std::thread> writers;
        for (int i = 0; i < 8; ++i) {
            writers.emplace_back([&] {
                std::error_code writeError;
                bool made = false;
                if (!Unlock(root, "Spring", writeError, &made)) concurrentOk = false;
                if (made) ++createdCount;
            });
        }
        for (auto& writer : writers) writer.join();
        Require(concurrentOk && createdCount == 1 && ReadMarker(root, "Spring", ec) == Marker::Unlocked,
                "simultaneous unlocks create exactly one notification");
        {
            std::ofstream invalid(root / "all-snacks");
            invalid << "not a marker";
        }
        Require(ReadMarker(root, "all-snacks", ec) == Marker::Error, "malformed marker is not unlocked");
        Require(!Unlock(root, "all-snacks", ec), "malformed marker is not overwritten");
        {
            std::string problem;
            const std::vector<std::string> ids{"Map", "Spring", "Shovel", "all-snacks"};
            Require(!ResetMarkers(root, ids, problem) && problem.find("all-snacks") != std::string::npos,
                    "a reset stops at a marker that isn't a folder");
            Require(ReadMarker(root, "Map", ec) == Marker::Unlocked && ReadMarker(root, "Spring", ec) == Marker::Unlocked,
                    "a stopped reset removes nothing");
            std::filesystem::create_directories(root / "Shovel" / "inside");
            Require(!ResetMarkers(root, std::vector<std::string>{"Map", "Shovel"}, problem) &&
                        problem.find("not empty") != std::string::npos && ReadMarker(root, "Map", ec) == Marker::Unlocked,
                    "a reset stops at a marker that isn't empty");
            std::filesystem::remove_all(root / "Shovel", ec);
            Require(ResetMarkers(root, std::vector<std::string>{"Map", "Spring", "Shovel"}, problem) && problem.empty(),
                    "a reset passes over missing markers");
            Require(ReadMarker(root, "Map", ec) == Marker::Locked && ReadMarker(root, "Spring", ec) == Marker::Locked,
                    "a reset locks the achievements again");
            Require(Unlock(root, "Map", ec, &created) && created, "an achievement unlocks again after a reset");
            Require(ResetMarkers(root / "missing", ids, problem), "a reset without an achievements folder is fine");
        }

        struct Events {
            std::vector<std::string> seen;
        } events;
        AchievementEvents<kCount> bridge;
        bridge.Subscribe({
            &events,
            [](void* context, const char* id, ObservationSource source, bool created) {
                auto& seen = static_cast<Events*>(context)->seen;
                seen.push_back(std::string(id) + (source == ObservationSource::BossDefeat ? ":boss" : ":progress") +
                               (created ? ":created" : ":existing"));
            },
            [](void* context) { static_cast<Events*>(context)->seen.push_back("save-read"); }
        });
        bridge.Observe(0, "Map", ObservationSource::Progress, false);
        bridge.Observe(0, "Map", ObservationSource::Progress, false);
        Require(events.seen == std::vector<std::string>{"Map:progress:existing"}, "existing progress reported once");
        bridge.SaveRead();
        bridge.SaveRead();
        bridge.Frame();
        bridge.Observe(0, "Map", ObservationSource::Progress, false);
        bridge.Observe(1, "boss-black-knight", ObservationSource::BossDefeat, true);
        bridge.Observe(1, "boss-black-knight", ObservationSource::BossDefeat, false);
        Require(events.seen == std::vector<std::string>{"Map:progress:existing", "save-read", "save-read",
                                                         "Map:progress:existing", "boss-black-knight:boss:created",
                                                         "boss-black-knight:boss:existing"},
                "save reads reset progress observations and boss defeats remain observable");
        bridge.Subscribe({});
        bridge.SaveRead();
        bridge.Frame();
        bridge.Observe(0, "Map", ObservationSource::Progress, false);
        Require(events.seen.size() == 6, "unsubscribed events do not call the old observer");
        size_t saves = 0;
        bridge.Subscribe({&saves, nullptr, [](void* context) { ++*static_cast<size_t*>(context); }});
        std::thread saveReader([&] { for (int i = 0; i < 100; ++i) bridge.SaveRead(); });
        saveReader.join();
        bridge.Frame();
        Require(saves == 100, "save reads can be reported from another thread");
        size_t frames = 0;
        bridge.Subscribe({&frames, nullptr, nullptr, [](void* context) { ++*static_cast<size_t*>(context); }});
        bridge.Frame();
        bridge.Frame();
        Require(frames == 2, "subscribers can process each game frame");

        NotificationQueue notifications;
        notifications.Push(0, 0);
        Require(!notifications.Advance(0, false), "cutscene defers notification");
        Require(!notifications.Advance(2000, true), "wait for stable play");
        Require(!notifications.Advance(2999, true) && !notifications.Visible(), "stable-play delay");
        Require(notifications.Advance(3000, true) && notifications.Visible() == 0,
                "notification starts (and its sound) after a second of play");
        Require(!notifications.Advance(3001, true) && notifications.Visible() == 0, "the sound starts only once");
        notifications.Push(1, 3100);
        Require(!notifications.Advance(4000, true), "one notification at a time");
        Require(!notifications.Advance(4500, false) && !notifications.Visible(),
                "cutscene hides and pauses active notification");
        Require(!notifications.Advance(10000, true) && notifications.Visible() == 0,
                "notification resumes without replaying sound");
        Require(!notifications.Advance(11000, true), "active notification remains queued");
        Require(notifications.Advance(13000, true) && notifications.Visible() == 1,
                "next unlock is shown after the first finishes");
        notifications.Push(2, 13100);
        notifications.DropPending();
        Require(!notifications.Advance(20000, true) && !notifications.Visible(),
                "after the launcher's quiet, toasts not started yet are dropped");

        {
            // RecompLauncher started the game: a toast waits 2 s for its quiet.
            HeldNotifications held;
            std::vector<std::pair<size_t, uint64_t>> pushed;
            auto push = [&](size_t index, uint64_t at) { pushed.push_back({index, at}); };
            held.Hold(4, 1000);
            held.Hold(5, 1500);
            held.Release(2999, false, push);
            Require(pushed.empty(), "held for 2 s");
            held.Release(3000, false, push);
            Require(pushed.size() == 1 && pushed[0] == std::make_pair(size_t{4}, uint64_t{1000}),
                    "no quiet in 2 s: the game shows it, queued at its unlock time");
            held.Release(3200, true, push);
            Require(pushed.size() == 1 && held.Empty(), "quiet: the held toast is dropped");
            held.Hold(6, 4000);
            held.Release(9000, true, push);
            Require(pushed.size() == 1 && held.Empty(), "after quiet, no local toast");
            NotificationQueue queue;
            queue.Push(4, 1000);
            Require(!queue.Advance(3000, true) && queue.Advance(4000, true) && queue.Visible() == 4,
                    "a toast released after the hold shows (with its sound) after a second of play");
        }
        {
            size_t scans = 0;
            AchievementEvents<kCount> scanned;
            EventCallbacks callbacks;
            callbacks.context = &scans;
            callbacks.progressScan = [](void* context) { ++*static_cast<size_t*>(context); };
            scanned.Subscribe(callbacks);
            scanned.ProgressScan();
            scanned.Frame();
            Require(scans == 1, "subscribers hear each progress scan");
        }

        std::map<uint32_t, uint32_t> memory;
        auto read = [&](uint32_t address, uint32_t& value) {
            auto it = memory.find(address);
            if (it == memory.end()) return false;
            value = it->second;
            return true;
        };
        std::set<std::string> awarded;
        auto grant = [&](const char* id) { awarded.insert(id); };
        Require(!Observe(read, grant), "missing state is not a complete progress snapshot");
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
        for (const BossMovie& boss : kBossMovies) {
            const uint32_t entry = kMovieTable + boss.movie * kMovieEntrySize;
            memory[entry] = 0;
            memory[entry + 8] = 0x63696E30u | boss.movie;  // "cinN"
            memory[entry + 12] = 0;
        }
        Require(Observe(read, grant), "complete progress snapshot");
        Require(awarded == std::set<std::string>{"powerup-map", "powerup-springs"}, "only real collected power-ups");
        memory[kMovieTable + 3 * kMovieEntrySize] = 1;
        memory[kMovieTable + 7 * kMovieEntrySize] = 1;
        Require(Observe(read, grant), "progress snapshot with defeat movies played");
        Require(awarded.count("boss-black-knight") && awarded.count("boss-redbeard") &&
                    !awarded.count("boss-green-ghost"),
                "a played defeat movie shows its boss beaten");
        awarded.clear();
        memory[kMovieTable + 7 * kMovieEntrySize + 8] = 0x63696E38;  // "cin8": not the table we know
        Require(!Observe(read, grant), "a renamed movie entry is not a complete progress snapshot");
        Require(!awarded.count("boss-redbeard") && awarded.count("boss-black-knight"),
                "a renamed movie entry grants nothing, the others still count");
        memory[kMovieTable + 7 * kMovieEntrySize + 8] = 0x63696E37;
        awarded.erase("boss-black-knight");
        memory[no100f_progress::kSnacksCollected] = no100f_progress::kSnackTotal;
        memory[no100f_progress::kFinished] = 1;
        memory[no100f_devmenu::kWarpTable + 4] = 1;
        Require(Observe(read, grant), "completed progress snapshot");
        Require(awarded.count("all-snacks") && awarded.count("all-warps") && awarded.count("boss-mastermind"),
                "all snacks, warps and finished game");
        awarded.clear();
        memory[no100f_devmenu::kWarpTable + 8] = 0;
        memory[no100f_progress::kSnacksCollected]++;
        memory[kMapReceived] = 2;
        memory[no100f_progress::kFinished] = 2;
        for (const BossMovie& boss : kBossMovies) memory[kMovieTable + boss.movie * kMovieEntrySize + 12] = 0x31000000;
        Require(!Observe(read, grant), "invalid state is not a complete progress snapshot");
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
