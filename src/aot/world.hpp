#pragma once
#include "aot/traffic.hpp"
#include "guest/actor_fades.hpp"
#include "ipc/wire.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace guest {
// A car's fore/aft weight transfer excites the same springs even for a
// walking-speed stop. Remember how each braking run started, before the
// original pedal dispatcher consumes the controls and clears the velocity.
class BrakePitch : private WorldMemory {
    struct Stop {
        uint32_t body, wheels, driver;
        bool gentle;
        float pitch, remaining{};

        bool matches(uint32_t carBody, uint32_t axle, uint32_t occupant) const {
            return body == carBody && wheels == axle && driver == occupant;
        }
    };
    std::unordered_map<uint32_t, Stop> stops;
    static constexpr float lowSpeed = 5.f; // m/s
    static constexpr uint32_t stride = 0x48, travel = 0x3c, rate = 0x40;

    static float difference(const Backend& cpu, uint32_t wheels, uint32_t field) {
        const auto first = wheels + field;
        return .25f * (get<float>(cpu, first) + get<float>(cpu, first, stride) -
                       get<float>(cpu, first, 2 * stride) - get<float>(cpu, first, 3 * stride));
    }

  public:
    void clear() { stops.clear(); }
    void forget(uint32_t id) { stops.erase(id); }
    void observe(const Backend& cpu, uint32_t id, float dt) {
        if (get(cpu, id, 0x84) != 4 || !(dt > 0 && dt <= .1f))
            return forget(id);
        const auto body = get(cpu, id, 0x250), wheels = get(cpu, id, 0x88), driver = get(cpu, id, 0x280);
        if (!body || !wheels || !driver)
            return forget(id);
        auto it = stops.find(id);
        if (it != stops.end() && !it->second.matches(body, wheels, driver)) {
            stops.erase(it);
            it = stops.end();
        }
        // 0x1133dd gives the signed player pedal precedence over the AI flags.
        const auto flags = get(cpu, id, 0x180);
        float input = get<float>(cpu, id, 0x3dc);
        if (!input)
            input = (flags & 1) ? 1.f : (flags & 2) ? -1.f : 0.f;
        const bool handbrake = get<float>(cpu, id, 0x264) > 0;
        if (!input && !handbrake && it == stops.end())
            return;
        const float x = get<float>(cpu, body, 0x40), y = get<float>(cpu, body, 0x44);
        const float along = x * get<float>(cpu, id, 0x3c) + y * get<float>(cpu, id, 0x40);
        const float speed2 = x * x + y * y;
        if (speed2 > .001f && (handbrake || input * along < 0)) {
            if (it == stops.end()) {
                const bool gentle = speed2 < lowSpeed * lowSpeed;
                Stop stop{body, wheels, driver, gentle, gentle ? difference(cpu, wheels, travel) : 0.f};
                it = stops.emplace(id, stop).first;
            }
            it->second.remaining = .2f;
        } else if (it == stops.end() || (it->second.remaining -= dt) <= 0 || input * along > .25f) {
            return forget(id);
        }
        // Return from acceleration lean without overshoot. Settle the last
        // 1.5 mm exactly so residual spring motion can't flip the pitch sign.
        if (it->second.gentle) {
            auto& pitch = it->second.pitch;
            pitch *= std::exp(-30.f * dt);
            if (std::abs(pitch) < .15f)
                pitch = 0;
        }
    }
    void settle(Backend& cpu, uint32_t id) {
        const auto it = stops.find(id);
        if (it == stops.end() || !it->second.gentle)
            return;
        const auto wheels = get(cpu, id, 0x88);
        if (get(cpu, id, 0x84) != 4 || !it->second.matches(get(cpu, id, 0x250), wheels, get(cpu, id, 0x280)))
            return forget(id);
        for (unsigned i = 0; i < 4; ++i)
            if (!get<uint8_t>(cpu, wheels, stride * i + 0x34))
                return forget(id);
        // Change just the front-minus-rear component of the four springs.
        // Keep heave, roll, road contact and the rigid body's velocity intact.
        const float offset = it->second.pitch - difference(cpu, wheels, travel);
        const float velocity = difference(cpu, wheels, rate);
        for (unsigned i = 0; i < 4; ++i) {
            const auto wheel = wheels + i * stride;
            const float sign = i < 2 ? 1.f : -1.f;
            put(cpu, wheel + travel, get<float>(cpu, wheel, travel) + sign * offset);
            put(cpu, wheel + rate, get<float>(cpu, wheel, rate) - sign * velocity);
        }
    }
};

// Data layout of the verified 1.0.0 image. The matching instruction sites
// are checked at translation time in image.rs. No native pointers or file
// changes are needed to switch either multiplier while paused.
class WorldSettings : private WorldMemory {
    static constexpr uint32_t pool = 0x18000000, params = pool + 4096, profile = 0x949a00;
    static constexpr uint32_t centres[][2] = {
        {0x688cc0, 0x688cf0}, {0x689120, 0x689130}, {0x688ce0, 0x688d10}};
    using Point = std::array<float, 2>;
    struct Grid {
        float radius, margin;
        bool atOrigin;
    };
    std::unordered_map<uint32_t, Grid> grids;
    std::array<Point, 3> outer{}, inner{};
    unsigned distance = 0, population = 1, band = 1;
    uint32_t originalFull = 0, originalFar = 0;
    bool haveCentres = false;
    wire::WorldStats stats{};
    ActorFades& fades;

    Traffic traffic;
    BrakePitch brakePitch;
    unsigned parkingLimos = 0;
    bool racing = false, added = false;
    float phaseOffset = 0;

    // The 1.0.0 fixed-step loop at 0x1a1ef3 adds integer milliseconds,
    // subtracts 1/60 s per physics step and leaves the fraction at +0xb4.
    // Near either edge, 1 ms of jitter can give a car two advances and
    // then none. Keep a small margin, accounting for the previous shift
    // first so that the correction cannot accumulate or hide a long frame.
    void paceVehicle(Backend& cpu, bool camera) {
        constexpr uint32_t remainder = profile + 0xb4;
        constexpr float tick = 1.f / 60, margin = .002f, limit = .003f;
        const auto player = get(cpu, 0x689ea8);
        const bool driving = camera && !racing && player && get(cpu, player, 4 + 0x558);
        if (!driving && !phaseOffset)
            return;
        const auto value = get<float>(cpu, remainder);
        if (!(value >= 0 && value < tick)) {
            phaseOffset = 0;
            return;
        }
        const float original = value - phaseOffset;
        const float target = driving ? std::clamp(original, margin, tick - margin) : original;
        const float adjusted = original + std::clamp(target - original, -limit, limit);
        // Never feed a negative or complete step back into the original loop.
        // On exit repay any remaining fraction as soon as it fits.
        const float next = std::clamp(adjusted, 0.f, std::nextafter(tick, 0.f));
        phaseOffset = next - original;
        if (next != value)
            put(cpu, remainder, next);
    }
    static bool ambientKind(unsigned kind) { return kind == 3 || kind == 8 || kind == 17; }
    static unsigned category(const Backend& cpu, unsigned type) {
        return type < 256 ? get<uint8_t>(cpu, get(cpu, 0x63e174), type) : 0;
    }
    static bool actor(const Backend& cpu, uint32_t object) {
        const auto kind = category(cpu, get<uint8_t>(cpu, object, 0x24));
        return object && (kind == 3 || kind == 4 || kind == 8) && object != get(cpu, 0x689ea8) + 4 &&
               (kind == 8 || !(get(cpu, object, 0x180) & 0x20000000));
    }
    void applyDistance(Backend& cpu, unsigned scale) {
        if (!originalFull || !originalFar || distance == scale)
            return;
        distance = scale;
        stats.full = originalFull * scale;
        stats.distant = originalFar * scale;
        put(cpu, profile + 12, stats.full);
        put(cpu, profile + 16, stats.distant);
        if (get<uint8_t>(cpu, 0xa06d70))
            put(cpu, 0xa06d78, float(stats.full));
        if (get<uint8_t>(cpu, 0xa06d80))
            put(cpu, 0xa06d88, float(stats.full) * get<float>(cpu, 0x5f096c));
    }
    void cells(Backend& cpu, uint32_t grid, uint32_t sp) {
        using XYZ = std::array<float, 3>;
        const auto pos = get<XYZ>(cpu, get(cpu, sp + 8));
        const auto previous = get<XYZ>(cpu, grid, 0x1a4);
        Grid current{get<float>(cpu, sp + 12), get<float>(cpu, sp + 16), pos == XYZ{}};
        const auto it = grids.find(grid);
        const bool fresh = previous == XYZ{} && (it == grids.end() || !it->second.atOrigin);
        // The original empty grid is centred on zero. At larger radii it
        // would skip the initial collision load for downtown.
        if (fresh && distance > 1)
            put(cpu, grid + 0x1a4, XYZ{-1.e7f, -1.e7f, -1.e7f});
        const auto old = fresh || it == grids.end() ? current : it->second;
        put(cpu, params + 32, old.radius);
        put(cpu, params + 48, old.radius + old.margin);
        grids[grid] = current;
    }
    void setBand(Backend& cpu, unsigned scale) {
        if (!haveCentres || band == scale)
            return;
        for (size_t i = 0; i < outer.size(); ++i) {
            Point shifted = outer[i];
            for (size_t k = 0; k < 2; ++k)
                shifted[k] += (outer[i][k] - inner[i][k]) * float(scale - 1);
            put(cpu, centres[i][0], shifted);
        }
        band = scale;
    }
    void refreshCentres(Backend& cpu, unsigned selected) {
        const auto race = get(cpu, get(cpu, 0x689e98), 8);
        const auto state = get(cpu, race, 0x14);
        racing = state == 1 || state == 2;
        population = racing ? 1 : selected;
        if (racing)
            traffic.reset();
        // 18 cars, 14 pedestrians and 10 parked vehicles share a budget
        // with six other slots. A full-width comparison also works above 127.
        put(cpu, params, 6u + 42u * population);
        const float keep = population > 1 ? 16800.f : 14000.f;
        put(cpu, params + 4, keep * keep);
        for (size_t i = 0; i < outer.size(); ++i) {
            outer[i] = get<Point>(cpu, centres[i][0]);
            inner[i] = get<Point>(cpu, centres[i][1]);
        }
        band = 1;
        haveCentres = true;
        setBand(cpu, population);
    }

  public:
    explicit WorldSettings(ActorFades& transitions) : fades(transitions) {}
    void initialize(Backend& cpu) {
        cpu.map(pool, 8192, readable | writable);
        put(cpu, params, 48u);
        put(cpu, params + 4, 14000.f * 14000.f);
        put(cpu, params + 28, 45000u);
    }
    wire::WorldStats frame(Backend& cpu, const wire::Enhancements& options, bool camera = false) {
        stats.physicsSteps = get(cpu, profile, 0xb0);
        paceVehicle(cpu, camera);
        applyDistance(cpu, unsigned(options.drawDistance));
        added = false;
        fades.advance(options.npcFade());
        const auto counts = get(cpu, get(cpu, 0x68551c), 0x414);
        stats.cars = get(cpu, counts, 3 * 4);
        stats.people = get(cpu, counts, 8 * 4);
        stats.parked = get(cpu, counts, 17 * 4);
        return stats;
    }
    uint32_t dispatch(Backend& cpu, const wire::Enhancements& options) {
        const auto sp = cpu.reg(Reg::esp), next = get(cpu, sp), self = get(cpu, sp + 4);
        auto resume = [&] {
            cpu.set(Reg::esp, sp + 4);
            return next;
        };
        switch (next) {
        case 0x1a8c6b: // profile was just deserialized
            originalFull = get(cpu, profile + 12);
            originalFar = get(cpu, profile + 16);
            put(cpu, params + 28, originalFull);
            distance = 0;
            population = band = 1;
            put(cpu, params, 48u);
            put(cpu, params + 4, 14000.f * 14000.f);
            grids.clear();
            fades.clear();
            traffic.reset();
            brakePitch.clear();
            parkingLimos = 0;
            racing = added = false;
            haveCentres = false;
            stats = {};
            phaseOffset = 0;
            applyDistance(cpu, unsigned(options.drawDistance));
            // Allocate once, before any broad-phase objects exist. This also
            // covers a live Original -> 4x change. Both initialization paths
            // in the translated program use the same power-of-two sizes.
            put(cpu, 0x649680, 0x40000u);
            return 0x2025a;
        case 0x135a5f:
            cells(cpu, self, sp);
            return 0x5ed73e;
        case 0x1bf2a5:
        case 0x1bf405: {
            const auto used = get(cpu, self, 0x50);
            if (used >= get(cpu, 0x649680) || get(cpu, self, 0x24) == UINT32_MAX) {
                cpu.set(Reg::eax, UINT32_MAX);
                return resume();
            }
            stats.proxies = std::max(stats.proxies, used + 1);
            return 0x1b9e50;
        }
        case 0x81ae3: {
            // Expand the original constructor loop itself, so ownership,
            // initialization and cleanup use exactly the normal game paths.
            const auto bp = cpu.reg(Reg::ebp);
            auto count = cpu.reg(Reg::eax);
            const auto type = get(cpu, bp - 0x410);
            const auto kind = category(cpu, type);
            const auto used = get(cpu, bp - 0x41c);
            if (kind == 3 || kind == 4 || kind == 8)
                count *= 4;
            if (used > 1024 || count > 1024 - used)
                throw std::runtime_error("Invalid ambient actor pool size");
            stats.pool = used + count;
            cpu.set(Reg::eax, count);
            put(cpu, bp - 0x418, count);
            return resume();
        }
        case 0x1a23a1:
            refreshCentres(cpu, unsigned(options.npcDensity));
            cpu.set(Reg::edi, get(cpu, cpu.reg(Reg::esi), 0x7a8348));
            return resume();
        case 0x82afd: {
            const bool ambient = ambientKind(get(cpu, self, 0x28));
            setBand(cpu, ambient ? population : 1);
            // Spread replenishment after a density increase across frames.
            if (ambient && population > 1 && added) {
                cpu.set(Reg::eax, 0);
                return resume();
            }
            return 0x80272;
        }
        case 0x58777: {
            // Reproduce mov [ebp-28h],ecx. The native iterator uses both
            // copies of the starting edge and still validates every exit.
            const auto bp = cpu.reg(Reg::ebp);
            auto edge = cpu.reg(Reg::ecx);
            if (!racing)
                edge = traffic.route(cpu, bp, edge);
            cpu.set(Reg::ecx, edge);
            put(cpu, bp - 0x28, edge);
            return resume();
        }
        case 0xc9cd7: {
            // The driver's moving branch normally brakes to zero here.
            // Use its own arrival branch when the approach is already clear.
            const auto approach = racing ? Traffic::Approach::normal : traffic.approach(cpu, self);
            if (approach == Traffic::Approach::normal)
                return 0x6ed2c;
            resume();
            return approach == Traffic::Approach::arrived ? 0xc9cd9 : next;
        }
        case 0x6ecef:
            Traffic::steer(cpu, sp, self, stats);
            return cpu.reg(Reg::ecx);
        case 0x1a1eb8: {
            // This vehicle pass takes elapsed milliseconds. By the later
            // fixed step (0x1a1f80) the wheel force is already latched.
            const auto dt = float(get(cpu, sp + 8)) / 1000.f;
            traffic.step(cpu, self, dt, racing, stats);
            brakePitch.observe(cpu, self, dt);
            return get(cpu, cpu.reg(Reg::ecx), 0xa0);
        }
        case 0xfd4cf: {
            const auto id = cpu.reg(Reg::edi);
            brakePitch.settle(cpu, id);
            cpu.set(Reg::eax, get(cpu, id, 0x10)); // original mov eax,[edi+10h]
            return resume();
        }
        case 0x7fe9e: {
            const auto kind = get(cpu, self, 0x28), marker = get(cpu, sp + 8);
            if ((population > 1 && kind == 3 && traffic.blocked(cpu, marker)) ||
                (!racing && kind == 17 && traffic.parkingBlocked(cpu, marker, false))) {
                ++stats.blocked;
                cpu.set(Reg::eax, 1);
                return resume();
            }
            return 0x7fbea;
        }
        case 0x803dd: {
            const auto bp = cpu.reg(Reg::ebp);
            const auto kind = get(cpu, get(cpu, bp + 8), 0x28);
            auto limit = cpu.reg(Reg::edi);
            if (ambientKind(kind) && population > 1 && limit <= 255) {
                const unsigned cap = kind == 3 ? 18 : kind == 8 ? 14 : 10;
                cpu.set(Reg::edi, population * std::min(cap, limit));
            }
            cpu.set(Reg::edx, get(cpu, bp - 0x18));
            return resume();
        }
        case 0x827ac: {
            const auto bp = cpu.reg(Reg::ebp), source = get(cpu, bp, 8);
            cpu.set(Reg::eax, source); // displaced mov eax,[ebp+8]
            const auto check = resume();
            // Only one in four eligible Limo candidates may try the pool.
            // Use the original next-model branch, without drawing from the
            // game's RNG or removing an object from the pool.
            if (!racing && cpu.reg(Reg::esi) == Traffic::limoType && get(cpu, source, 0x28) == 17 &&
                (traffic.parkingBlocked(cpu, get(cpu, bp, 12), true) || ++parkingLimos % 4 != 0))
                return 0x8289f;
            return check;
        }
        case 0x8288e: // an object just left the ambient spawn pool
            if (actor(cpu, self)) {
                traffic.forget(self);
                brakePitch.forget(self);
                added = true;
                ++stats.spawned;
                if (options.npcFade())
                    fades.born(self);
            }
            return 0x22cc6;
        case 0x82992: {
            // Only the stack copy is shared by all three position setters.
            // The parking marker belongs to the map and can be reused.
            const auto bp = cpu.reg(Reg::ebp);
            if (!racing && get(cpu, get(cpu, bp, 8), 0x28) == 17 && get(cpu, sp + 8) == bp - 0x70)
                traffic.placeParked(cpu, self, get(cpu, bp, 12), bp - 0x70);
            return get(cpu, cpu.reg(Reg::eax), 0x6c);
        }
        case 0x1a1baf:   // normal keep check
        case 0x1a93ed: { // native removal
            const auto object = get(cpu, sp + 8);
            const bool retire = next == 0x1a1baf;
            const auto world = get(cpu, 0x949a54);
            if (retire && (!world || racing || !actor(cpu, object) || !traffic.retire(cpu, object)))
                return 0x1a8f6a;
            if (actor(cpu, object)) {
                if (options.npcFade() && fades.deferRemoval(object)) {
                    cpu.set(Reg::eax, object);
                    return resume();
                }
                ++stats.removed;
            }
            if (retire) {
                // Same world and argument layout as the original removal
                // site. Preserve its list iterator and the existing NPC fade.
                put(cpu, sp + 4, world);
                // Count stalled vehicles separately from their drivers.
                if (category(cpu, get<uint8_t>(cpu, object, 0x24)) != 8)
                    ++stats.recycled;
            }
            brakePitch.forget(object);
            traffic.removed(cpu, object);
            return 0x20ed0;
        }
        default:
            throw std::runtime_error("Unexpected world settings site");
        }
    }
};
} // namespace guest
