#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <unordered_map>

namespace guest {
// Only the ambient pool calls born(). Ordinary mission objects, the player,
// props and the first scene after a load have no synthetic fade state.
class ActorFades {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        float alpha;
        bool leaving;
        double lastRequest;
    };
    std::unordered_map<uint32_t, Entry> entries;
    Clock::time_point last{};
    double time = 0;

  public:
    void clear() { entries.clear(); }
    void advance(bool enabled, Clock::time_point now = Clock::now()) {
        if (!enabled)
            clear();
        const double dt = std::clamp(std::chrono::duration<double>(now - last).count(), 0., .1);
        last = now;
        time += dt;
        for (auto& [object, entry] : entries) {
            // The native keep test may change its mind when the player
            // turns around. Resume from the current opacity in that case.
            if (entry.leaving && time - entry.lastRequest > .25)
                entry.leaving = false;
            entry.alpha = std::clamp(entry.alpha + float(dt) * (entry.leaving ? -1.f : 1.f), 0.f, 1.f);
        }
        std::erase_if(entries, [](auto& e) { return !e.second.leaving && e.second.alpha >= 1; });
    }
    float opacity(uint32_t object) const {
        auto it = entries.find(object);
        return it == entries.end() ? 1.f : it->second.alpha;
    }
    void born(uint32_t object) { entries[object] = {0, false, time}; }
    bool deferRemoval(uint32_t object) {
        auto [it, fresh] = entries.try_emplace(object, Entry{1, true, time});
        if (it->second.alpha <= 0) {
            entries.erase(it);
            return false;
        }
        it->second.leaving = true;
        it->second.lastRequest = time;
        return true;
    }
};
} // namespace guest
