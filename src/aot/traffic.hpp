#pragma once
#include "aot/backend.hpp"
#include "ipc/wire.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <vector>

namespace guest {
struct WorldMemory {
    template <class T = uint32_t> static T get(const Backend& cpu, uint32_t p, uint32_t offset = 0) {
        T value{};
        if (p)
            cpu.tryRead(uint64_t(p) + offset, &value, sizeof value);
        return value;
    }
    template <class T> static void put(Backend& cpu, uint32_t p, const T& value) {
        cpu.write(p, &value, sizeof value);
    }
};

// The world list, driver links and control fields here belong to Mac 1.0.0.
// See the PC port's fix_ai_steer.c and density.c. Never call into guest memory
// from native C++. All virtual dispatch still goes through the translated code.
class Traffic : private WorldMemory {
    static constexpr uint32_t vehicles = 0x68a788, player = 0x689ea8;
    static constexpr uint32_t car = 0x656068, bike = 0x656228, scripted = 0x20000000;
    struct XY {
        float x, y;
        XY operator-(XY q) const { return {x - q.x, y - q.y}; }
        XY operator+(XY q) const { return {x + q.x, y + q.y}; }
        XY operator*(float s) const { return {x * s, y * s}; }
        float dot(XY q) const { return x * q.x + y * q.y; }
        float cross(XY q) const { return x * q.y - y * q.x; }
        float squared() const { return dot(*this); }
    };
    struct Position {
        XY xy;
        float z;
    };
    // World coordinates are centimetres, body velocities are metres/second.
    static constexpr float sameLane = 210.f, reverseClearance = 700.f, queueGap = 820.f;
    static constexpr float crossingClearance = 360.f, clearTail = 520.f;
    static constexpr float carPassSpacing = 280.f, bikePassSpacing = 195.f, carRoadMargin = 125.f;
    static constexpr float parkedHalfLength = 220.f, limoHalfLength = 440.f;
    struct Vehicle {
        uint32_t id{}, driver{}, body{};
        Position pos{};
        XY forward{}, velocity{};
        bool ambient{}, chased{}, mine{}, pushing{}, motorcycle{}, limo{}, cruising{}, parked{};
        // Links are built once the entire fleet is in place, before any
        // driver's inputs change. They are valid for this vehicle pass only.
        const Vehicle* ahead{};
        Vehicle* rear{};
        const Vehicle* priority{};
        float stoppedAt = std::numeric_limits<float>::infinity();
        bool rearBlocked{}, playerNear{}, recovering{}, stuck{}, makeRoom{};
        bool spacing{}, parkingNearby{}, holding{};
        uint32_t passing{};

        float speed() const { return velocity.dot(forward); }
        float overhang() const { return limo ? limoHalfLength - parkedHalfLength : 0.f; }
        bool blockedExit(float distance) const {
            return stoppedAt < distance + crossingClearance + queueGap + 2 * overhang();
        }
        bool queue() const {
            return ahead && ahead->driver && ahead->forward.dot(forward) > .7f &&
                   std::abs((ahead->pos.xy - pos.xy).cross(forward)) < sameLane;
        }
        bool mutual() const {
            return cruising && ahead && ahead->cruising && ahead->ahead == this && !queue() &&
                   !ahead->queue();
        }
        bool close() const {
            if (!ahead)
                return false;
            // Native drivers can stop nose to nose at a full following gap.
            const float limit = (mutual() ? queueGap : 650.f) + overhang() + ahead->overhang();
            return (ahead->pos.xy - pos.xy).squared() < limit * limit;
        }
        bool protectedCar() const { return !ambient || playerNear || (ahead && ahead->mine); }
        bool canBackOut() const {
            // If both drivers see one another, let just one back out. Prefer
            // a car already reversing, then an open rear. With two open
            // rears, free the path with the smaller lateral overlap first.
            if (!ahead || ahead->ahead != this || ahead->protectedCar())
                return true;
            if (recovering != ahead->recovering)
                return recovering;
            if (rearBlocked != ahead->rearBlocked)
                return !rearBlocked;
            if (mutual()) {
                const XY d = ahead->pos.xy - pos.xy;
                const float advantage = std::abs(d.cross(ahead->forward)) - std::abs(d.cross(forward));
                if (std::abs(advantage) > 60.f)
                    return advantage > 0;
            }
            return id < ahead->id;
        }
    };
    struct Maneuver {
        XY origin{};
        float stalled{}, reversing{}, retry{}, yieldTime{}, hold{};
        bool back{}, retire{}, makingRoom{};
        XY heading{};
    };
    struct Branch {
        uint16_t triangle{}, edge{};
    };
    struct Route {
        std::array<Branch, 8> steps{};
        size_t count{}, next{};
        uint16_t exitLane{};
        XY exit{}, direction{}, entry{}, incoming{};
        XY corner{};
        float turn{}, extraClearance{};

        // Bound curvature at the rear axle, where a turning car cuts
        // closest to the curb. The front bumper alone can clear a signal
        // while the passenger door is still on a collision course.
        float steer(const Vehicle& v, bool wide, float wheel) const {
            if (!turn)
                return wheel;
            const XY toPost = corner - v.pos.xy;
            const float ahead = toPost.dot(v.forward);
            const float side = turn * toPost.cross(v.forward);
            const float rear = v.motorcycle ? 75.f : v.limo ? 270.f : 145.f;
            if (ahead < -rear || ahead > 850.f || side < -50.f || side > 500.f)
                return wheel;
            const float margin = (v.motorcycle ? 115.f : 180.f) + extraClearance;
            const float radius = v.motorcycle ? 310.f : (wide || v.limo) ? 740.f : 460.f;
            const float clearance = side - margin;
            // For a circular path, the corner must lie inside the circle
            // of radius R - margin about the instantaneous turn centre.
            // Allow for the steering ramp while approaching the corner.
            const float along = std::max(0.f, ahead + rear - std::clamp(v.speed() * 7.f, 0.f, 65.f));
            const float limit = clearance > 0
                                    ? 2 * radius * clearance / (clearance * (side + margin) + along * along)
                                    : std::max(-.32f, clearance / 110.f);
            const float weight = std::clamp((ahead + rear) / 95.f, 0.f, 1.f);
            return wheel - turn * weight * std::max(0.f, turn * wheel - limit);
        }
    };
    // Keep the lane basis fixed during a pass. Measuring sideways clearance
    // against the turning front axle can flip the chosen side every tick.
    struct Pass {
        uint32_t obstacle{}, body{};
        XY origin{}, axis{}, goal{};
        float offset{}, stalled{}, span{};
        float runup{}, backingTime{};
        bool spacing{}, reversing{};
    };
    struct Driver {
        uint32_t driver{}, body{}, seen{};
        Maneuver maneuver{};
        Route route{};
        Pass pass{};
        float retryPass{};
        XY start{}, target{};
        bool tracking{}, yielding{};
        float wheel{}, pressure{};
        float steeringDistance{}, rotation{};
        bool wideTurn() const {
            // Estimated full-lock radius above 8 m. Require some measured
            // steering before classifying; a straight cruise tells us nothing.
            return steeringDistance > .3f && rotation * 8.f < steeringDistance;
        }
    };
    std::vector<Vehicle> lane;
    std::unordered_map<uint32_t, Driver> actions;
    std::unordered_map<uint32_t, uint32_t> departingDrivers;
    uint32_t tick = 0;
    Position me{};
    bool havePlayer = false, playerDriving = false;
    static uint32_t hero(const Backend& cpu) {
        const auto p = get(cpu, player);
        return p ? p + 4 : 0;
    }
    static bool road(const Backend& cpu, uint32_t v) {
        const auto type = get(cpu, v);
        return type == car || type == bike;
    }
    static bool position(const Backend& cpu, uint32_t id, Position& p) {
        const auto node = get(cpu, id, 0x10);
        return node && cpu.tryRead(uint64_t(node) + 0x40, &p, sizeof p) && p.xy.squared() < 1.e13f &&
               std::isfinite(p.z);
    }
    // Driver +0x584 bit 2 denotes mission AI. Also exclude the player's
    // occupied vehicle during seat transitions and every scripted vehicle.
    static bool civilian(const Backend& cpu, uint32_t id, uint32_t driver, uint32_t who) {
        return driver && driver != who && id != get(cpu, who, 0x558) && get(cpu, driver, 0x558) == id &&
               get(cpu, id, 0x2a8) == 3 && !(get(cpu, driver, 0x584) & 4) &&
               !(get(cpu, id, 0x180) & scripted);
    }
    static bool cruising(const Backend& cpu, uint32_t driver) {
        // Free-driving road AI, not a mission, path list or pursuit state.
        return (get(cpu, driver, 0x584) & 0x400) && !get(cpu, driver, 0x49c) && !get(cpu, driver, 0x5e0);
    }
    // 0x58412 uses three neighbour streams and two one-way exclusions
    // per triangle. Junctions (layer 6) join road lanes (layer 3). Search
    // just this junction. The original navigator still generates every point.
    struct Junction {
        const Backend& cpu;
        const Vehicle& car;
        const std::vector<Vehicle>& fleet;
        bool wideTurn;
        uint32_t links, rules, indices, vertices;
        Route best{}, path{};
        float score = -100.f;
        XY continuation{};

        XY vertex(uint16_t index) const {
            auto i = get<uint16_t>(cpu, indices, 2u * index);
            return {4.f * get<int16_t>(cpu, vertices, 6u * i), 4.f * get<int16_t>(cpu, vertices, 6u * i + 2)};
        }
        void visit(uint16_t triangle, uint16_t previous, unsigned laneNumber, size_t depth, unsigned seed) {
            if (depth == path.steps.size() || triangle >= 0x5ffd || triangle % 3)
                return;
            for (size_t k = 0; k < depth; ++k)
                if (path.steps[k].triangle == triangle)
                    return;
            const auto flags = get<uint8_t>(cpu, rules, triangle / 3);
            const unsigned lanes = std::max(1u, unsigned(flags >> 6));
            for (unsigned i = 0; i < 3; ++i) {
                const auto edge = uint16_t((seed + i) % 3);
                if (edge + 1 == (flags & 3) || edge + 1 == ((flags >> 2) & 3))
                    continue;
                const auto stream = get(cpu, links, 4 * edge);
                if (!stream)
                    continue;
                const auto link = get<uint16_t>(cpu, stream, 2 * (triangle / 3));
                const auto next = uint16_t((link & 8191) * 3);
                if (next == previous || next == 0x5ffd)
                    continue;
                path.steps[depth] = {triangle, edge};
                if ((link >> 13) == 6 && continuation.squared() == 0) {
                    visit(next, triangle, laneNumber, depth + 1, seed);
                    continue;
                }
                if ((link >> 13) != 3)
                    continue;
                // The lane centre on the exit edge and its outward normal.
                const XY a = vertex(triangle + edge);
                const XY across = vertex(triangle + (edge + 1) % 3) - a;
                const float width = std::sqrt(across.squared());
                if (width < 100.f)
                    continue;
                XY out{across.y / width, -across.x / width};
                if ((vertex(triangle + (edge + 2) % 3) - a).dot(out) > 0)
                    out = out * -1.f;
                const auto useLane = std::min(laneNumber, lanes);
                const XY exit = a + across * ((useLane - .5f) / lanes);
                if (continuation.squared() > 0) {
                    // Short pieces of road between adjoining junctions can
                    // have a second fork before the body has finished yawing.
                    const float alignment = out.dot(continuation);
                    if (alignment > .7f && alignment > score) {
                        score = alignment;
                        best = path;
                        best.count = 1;
                    }
                    continue;
                }
                const auto delta = exit - car.pos.xy;
                const float forward = out.dot(car.forward);
                if (forward < -.4f || delta.dot(car.forward) < -100.f || delta.squared() > 6000.f * 6000.f)
                    continue;
                // Retain variation at a fork, but don't turn across a
                // neighbouring lane or follow a long arc back to our entry.
                float value = forward - .13f * float(depth);
                if (path.steps[0].edge == seed || (depth == 0 && i == 1))
                    value += 1.05f;
                // The entry lane belongs to the incoming road. Even a
                // single-lane connector may be fed by two parallel lanes.
                if (laneNumber > 1 && out.cross(car.forward) > .5f)
                    value -= 4.f;
                if (wideTurn && forward < .6f && delta.dot(car.forward) < 1000.f)
                    value -= 1.8f;
                const float bend = out.cross(car.forward);
                const float turn = std::abs(bend) > .60f ? std::copysign(1.f, bend) : 0.f;
                const XY corner = turn * (a - exit).cross(out) > 0 ? a : a + across;
                const float room = turn * (corner - exit).cross(out);
                // Where a choice exists, prefer an exit with room for
                // the body and the signal base on the inside of the turn.
                if (turn && room < (car.motorcycle ? 115.f : 180.f))
                    value -= 2.4f;
                for (const auto& other : fleet) {
                    if (!other.id || other.id == car.id || std::abs(other.pos.z - car.pos.z) > 300.f ||
                        other.speed() > 2.f)
                        continue;
                    const auto offset = other.pos.xy - exit;
                    if (offset.dot(out) >= 0 &&
                        offset.dot(out) < queueGap + car.overhang() + other.overhang() &&
                        std::abs(offset.cross(out)) < sameLane) {
                        value -= 2.5f;
                        break;
                    }
                }
                if (value > score) {
                    score = value;
                    best = path;
                    best.count = depth + 1;
                    best.exitLane = uint16_t(useLane);
                    best.exit = exit;
                    best.direction = out;
                    best.corner = corner;
                    best.turn = turn;
                }
            }
        }
    };
    void sample(const Backend& cpu) {
        ++tick;
        lane.clear();
        const auto who = hero(cpu), mine = get(cpu, who, 0x558);
        havePlayer = position(cpu, mine ? mine : who, me);
        playerDriving = mine != 0;
        const auto first = get(cpu, vehicles), end = get(cpu, vehicles + 4);
        if (!first || end <= first || end - first > 1024 * 4 || (end - first) % 4)
            return;
        lane.reserve((end - first) / 4);
        for (uint32_t ptr = first; ptr != end; ptr += 4) {
            auto& v = lane.emplace_back();
            const auto id = get(cpu, ptr);
            if (!road(cpu, id) || !position(cpu, id, v.pos))
                continue;
            v.id = id;
            v.driver = get(cpu, id, 0x280);
            v.body = get(cpu, id, 0x250);
            v.mine = id == mine || (who && v.driver == who);
            if (!v.body)
                continue;
            v.velocity = get<XY>(cpu, v.body, 0x40);
            // The rig's local -Y is the vehicle's forward vector (0x23da8).
            auto axis = get<XY>(cpu, get(cpu, id, 0x10), 0x20);
            const float len = std::sqrt(axis.squared());
            if (!(len > .001f && len < 1000.f))
                continue;
            v.forward = axis * (-1.f / len);
            v.ambient = civilian(cpu, id, v.driver, who);
            v.motorcycle = get(cpu, id) == bike;
            v.limo = get<uint8_t>(cpu, id, 0x24) == limoType;
            // Category 17 is a parking-space spawn, distinct from a driver
            // stopped in a queue. Recheck the seat and physics every tick.
            v.parked = !v.driver && !v.mine && get(cpu, id, 0x2a8) == 17 &&
                       !(get(cpu, id, 0x180) & scripted) && v.velocity.squared() < .16f;
            v.cruising = v.ambient && cruising(cpu, v.driver) && get<uint8_t>(cpu, v.driver, 0x450) &&
                         get(cpu, v.driver, 0x53c) == 250000;
            v.pushing = v.ambient && (get(cpu, id, 0x180) & 1) && get<float>(cpu, id, 0x18c) > 0;
            v.chased = !v.mine && who && v.driver && (get(cpu, id, 0x180) & scripted) &&
                       get(cpu, v.driver, 0x558) == id && (get(cpu, v.driver, 0x584) & 4) &&
                       get(cpu, v.driver, 0x64c) != who;
        }
        std::erase_if(actions, [&](const auto& pair) { return tick - pair.second.seen > 1; });
        for (auto& v : lane) {
            if (!v.ambient)
                continue;
            scan(v);
            const auto it = actions.find(v.id);
            if (it != actions.end() && it->second.driver == v.driver && it->second.body == v.body) {
                const auto& m = it->second.maneuver;
                v.holding = m.hold > 0 && m.reversing <= 0;
                v.recovering = m.reversing > 0 || v.holding;
                v.stuck = m.stalled >= 2.f && v.velocity.squared() < .25f;
                v.passing = v.cruising ? it->second.pass.obstacle : 0;
                v.spacing = v.passing && it->second.pass.spacing;
            }
        }
        // A pedestrian watching from the side can be within 6 m of both
        // cars. Check both links before choosing who can safely back out.
        if (havePlayer && !playerDriving) {
            for (auto& v : lane) {
                if (!v.playerNear || std::abs((me.xy - v.pos.xy).cross(v.forward)) < 300.f)
                    continue;
                if (v.recovering ||
                    (v.mutual() && v.velocity.squared() < .25f && v.ahead->velocity.squared() < .25f))
                    v.playerNear = false;
            }
        }
        // A boxed-in leader cannot start its normal reverse. Pass a request
        // down the actual queue. Only cars with a free rear can act on it.
        for (auto& v : lane) {
            if (v.holding || (!v.stuck && !v.recovering && !v.spacing) || (!v.spacing && v.protectedCar()) ||
                v.queue() || !v.canBackOut())
                continue;
            auto* front = &v;
            while (auto* next = front->rear) {
                if (next->protectedCar() || next->priority || next->passing || next->makeRoom ||
                    next->ahead != front || !next->queue() ||
                    std::abs((next->pos.xy - front->pos.xy).cross(front->forward)) >= sameLane)
                    break;
                next->makeRoom = true;
                front = next;
            }
        }
    }

    // A queue following a leader is not a blockage. Cross traffic, a parked
    // obstacle, or sustained throttle with no progress can justify backing up.
    void scan(Vehicle& v) {
        float closest = 1500.f, nearest = 1200.f, behind = std::numeric_limits<float>::infinity();
        if (havePlayer && std::abs(me.z - v.pos.z) < 300.f) {
            const XY d = me.xy - v.pos.xy;
            v.playerNear = d.squared() < 600.f * 600.f || (std::abs(d.cross(v.forward)) < 300.f &&
                                                           d.dot(v.forward) > 0 && d.dot(v.forward) < 1500.f);
            if (d.dot(v.forward) < 0 && d.dot(v.forward) > -reverseClearance - v.overhang() &&
                std::abs(d.cross(v.forward)) < 260.f)
                v.rearBlocked = true;
        }
        for (auto& other : lane) {
            if (!other.id || other.id == v.id || std::abs(other.pos.z - v.pos.z) > 300.f)
                continue;
            const XY d = other.pos.xy - v.pos.xy;
            const float ahead = d.dot(v.forward);
            const float lateral = std::abs(d.cross(v.forward));
            // Only pay for a lane-relative search on the approach to a
            // parking space. Keep the shorter queue/reverse scan independent.
            if (other.parked && ahead > 0 && ahead < 2500.f && lateral < 300.f + .36f * ahead)
                v.parkingNearby = true;
            // Look beyond the immediate obstacle. After leaving a normal
            // following gap the whole car still needs to clear the crossing.
            if (ahead > 0 && ahead - other.overhang() < v.stoppedAt && lateral < sameLane && other.driver &&
                v.forward.dot(other.forward) > .7f && other.speed() < 2.f)
                v.stoppedAt = ahead - other.overhang();
            // A parallel car entirely on the pavement must not mask the
            // actual obstruction, nor prevent the queue from opening.
            const bool offLane = other.parked && std::abs(v.forward.dot(other.forward)) > .9f &&
                                 lateral >= (v.motorcycle || other.motorcycle ? 185.f : 250.f);
            // The nose or tail of a long car can reach across our lane even
            // when its centre is well outside the normal detection strip.
            const float angle = std::abs(other.forward.cross(v.forward));
            const float across = other.overhang() * angle;
            const bool adjacent = other.ambient && lateral >= 230.f + across &&
                                  std::abs(v.forward.dot(other.forward)) > .96f &&
                                  std::abs(d.cross(other.forward)) >= 230.f + v.overhang() * angle;
            if (!offLane && !adjacent && lateral < 310.f + across) {
                if (ahead > 0 && ahead < closest) {
                    v.ahead = &other;
                    closest = ahead;
                } else if (ahead <= 0) {
                    const float extra = v.overhang() + other.overhang();
                    if (-ahead < behind && -ahead < queueGap + extra) {
                        v.rear = &other;
                        behind = -ahead;
                    }
                    const float closing = (other.velocity - v.velocity).dot(v.forward);
                    if (-ahead < reverseClearance + extra + 50.f * std::max(0.f, closing))
                        v.rearBlocked = true;
                }
            }
            if (other.chased) {
                const float separation = -d.dot(other.forward);
                // Yield for closing traffic or an existing obstruction, not
                // for a scripted car parked some distance behind us.
                const bool closing = (other.velocity - v.velocity).dot(other.forward) > .5f;
                if (separation > 0 && separation < nearest && (closing || separation < 480.f) &&
                    std::abs(d.cross(other.forward)) < 240.f) {
                    v.priority = &other;
                    nearest = separation;
                }
            }
        }
    }
    // Centre-to-centre distances in cm. Estimate the deceleration needed
    // to match the leader (or stop short of the conflict), then modulate
    // the pedal. A free road, including a free junction, needs no input.
    static float slowing(float speed, float room, float leader = 0) {
        const float closing = speed - leader;
        if (room <= 0 && leader < .5f)
            return speed > 1.f ? 1.f : .3f;
        if (closing < .25f || room > 40.f + 65.f * closing + 8.f * closing * closing)
            return 0;
        return std::clamp(5.f * closing * closing / std::max(10.f, room - 15.f * closing), .12f, 1.f);
    }
    static float crossing(const Vehicle& v, const Vehicle& other) {
        const auto d = other.pos.xy - v.pos.xy;
        const float turn = v.forward.cross(other.forward);
        const float speed = std::max(0.f, v.speed()), theirs = other.speed();
        if (std::abs(turn) < .65f) {
            // Nearly opposing paths have no useful line intersection.
            // Check lateral separation at closest approach, leaving adjacent
            // lanes alone. Each approaching car needs room to slow down.
            if (v.forward.dot(other.forward) >= 0 || speed < .5f || d.dot(other.forward) >= 0)
                return 0;
            const auto closing = v.forward * speed - other.forward * std::max(0.f, theirs);
            const float t = d.dot(closing) / closing.squared();
            const float width = v.motorcycle || other.motorcycle ? 155.f : sameLane;
            if (t <= 0 || (d - closing * t).squared() >= width * width)
                return 0;
            const float spacing = 510.f + v.overhang() + other.overhang();
            const float share = speed / (speed + std::max(0.f, theirs));
            return slowing(speed, (d.dot(v.forward) - spacing) * share);
        }
        const float here = d.cross(other.forward) / turn;
        const float there = d.cross(v.forward) / turn;
        const float stop = crossingClearance + v.overhang(), clear = crossingClearance + other.overhang();
        if (here <= 0 || here > 1550.f || there < -clear || there > 1700.f)
            return 0;
        // A late turn can put both noses inside the crossing. Stop the
        // yielding driver, but never trap one already leaving the conflict.
        if (here <= stop) {
            if (there <= 0 || there > clear || other.recovering || (speed < .1f && !v.pushing))
                return 0;
            const bool yield = std::abs(here - there) < 50.f ? v.id > other.id : here > there;
            return yield ? slowing(speed, 0) : 0.f;
        }
        const float arrival = here / (100.f * std::max(2.f, speed));
        const float room = here - stop;
        if (there <= clear) {
            // Release the follower as soon as the tail will be clear.
            if (theirs > 1.f && (there + clear) * speed < room * theirs)
                return 0;
        } else {
            if ((theirs < .5f && !other.pushing) || other.recovering)
                return 0;
            const float eta = there / (100.f * std::max(2.f, theirs));
            if (eta > 2.1f || other.blockedExit(there))
                return 0;
            if (!v.blockedExit(here) && !other.protectedCar() &&
                (std::abs(eta - arrival) < .22f ? other.id > v.id : eta > arrival))
                return 0;
        }
        if (speed < .5f)
            return v.pushing && room < 300.f ? .25f : 0.f;
        return slowing(speed, room);
    }
    struct Conflict {
        float immediate{}, following{}, throttle = 1.f;

        void follow(float speed, float roomCm, float lead) {
            // Keep 0.9 m plus 0.8 s of headway beyond the vehicle clearance.
            // Allow for 0.6 s of closing and the distance to match speeds
            // at the same 10 m/s² used by slowing().
            const float room = .01f * roomCm;
            const float closing = speed - lead;
            const float reserve = .9f + .8f * speed + .6f * closing + .05f * std::max(0.f, closing) * closing;
            const float spare = room - reserve;
            // Ease off over the last three metres, then taper the brake as
            // speeds match. Ignore small cruise fluctuations while there is
            // room to coast, shrinking the tolerance to zero near the queue.
            throttle = std::min(throttle, std::max(0.f, spare / 3.f));
            const float tolerance = std::clamp(.03f * (room - 2.f), 0.f, .12f);
            following = std::max(following, std::min({1.f, -.09f * spare, .3f * (closing - tolerance)}));
        }
    };
    Conflict conflict(const Vehicle& v) const {
        Conflict demand;
        const float speed = v.speed();
        for (const auto& other : lane) {
            if (!other.ambient || other.id == v.id || std::abs(other.pos.z - v.pos.z) >= 300.f)
                continue;
            const auto d = other.pos.xy - v.pos.xy;
            const float along = d.dot(v.forward);
            if (along <= 0 || along > 3600.f)
                continue;
            // Only extend the look-ahead for nearly parallel traffic. Keep
            // the original range for crossing, turning and opposing paths.
            const float alignment = v.forward.dot(other.forward);
            if (along > 1850.f && alignment < .95f)
                continue;
            if (alignment > .76f) {
                const bool small = v.motorcycle || other.motorcycle;
                if ((!v.pushing && speed <= .1f) ||
                    std::abs(d.cross(v.forward)) >= (small ? 155.f : sameLane))
                    continue;
                const float lead = std::max(0.f, other.velocity.dot(v.forward));
                const float room = along - (small ? 450.f : 560.f) - v.overhang() - other.overhang();
                demand.follow(speed, room, lead);
                if (along <= 1850.f)
                    demand.immediate = std::max(demand.immediate, slowing(speed, room, lead));
            } else
                demand.immediate = std::max(demand.immediate, crossing(v, other));
        }
        return demand;
    }
    // Leave an existing stronger brake alone, and never cancel a native
    // reverse just because a projected path crosses the vehicle's nose.
    static void brake(Backend& cpu, uint32_t v, float pressure = 1.f) {
        const auto flags = get(cpu, v, 0x180);
        if ((flags & 2) && get<float>(cpu, v, 0x190) >= pressure)
            return;
        put(cpu, v + 0x190, pressure);
        put(cpu, v + 0x180, (flags & ~9u) | 2u);
    }
    // Equivalent to the game's pedal and steer setters at 0x108708,
    // 0x108758 and 0x108780. Preserve unrelated flags, position and velocity.
    static void control(Backend& cpu, uint32_t v, bool reverse, bool right, float amount, float pedal = 1.f) {
        const uint32_t flags = get(cpu, v, 0x180) & ~0xfu;
        put(cpu, v + (reverse ? 0x190 : 0x18c), pedal);
        put(cpu, v + 0x174, uint8_t(right));
        put(cpu, v + 0x178, std::clamp(amount, 0.f, 1.f));
        put(cpu, v + 0x180, flags | (reverse ? 12u : 5u));
    }
    // Test the borrowed strip and the return gap against this tick's common
    // snapshot. A follower in our own lane must not lock the leader in place.
    bool passClear(const Vehicle& v, const Pass& p, float ahead, float lateral) const {
        const float horizon = std::clamp((ahead + 600.f) / 500.f, 1.2f, 7.f);
        const float end = std::max(650.f, ahead + 1100.f);
        const float low = std::min({0.f, lateral, p.offset});
        const float high = std::max({0.f, lateral, p.offset});
        if (havePlayer && std::abs(me.z - v.pos.z) < 300.f) {
            const float along = (me.xy - v.pos.xy).dot(p.axis);
            const float side = (me.xy - p.origin).cross(p.axis);
            const float margin = playerDriving ? 260.f : 190.f;
            if (along > -550.f && along < end && side > low - margin && side < high + margin)
                return false;
        }
        for (const auto& other : lane) {
            if (!other.id || other.id == v.id || other.id == p.obstacle ||
                std::abs(other.pos.z - v.pos.z) >= 300.f)
                continue;
            const float x = (other.pos.xy - p.origin).cross(p.axis);
            const float y = (other.pos.xy - v.pos.xy).dot(p.axis);
            // A moving leader can be followed through a long row. Keep a
            // full following gap, and still check its speed and merge space.
            const bool samePass = other.passing == p.obstacle && other.forward.dot(p.axis) > .8f;
            if (samePass && y > 0 && (other.spacing || y < queueGap))
                return false;
            const float clearance = v.motorcycle || other.motorcycle ? 165.f : 225.f;
            // The intermediate cars in a row stay on the kerb side of our
            // path. Recheck their actual clearance even after committing.
            if (other.parked && y >= ahead - p.span - 100.f && y <= ahead + 100.f &&
                std::abs(x - p.offset) >= clearance && (x - p.offset) * p.offset < 0)
                continue;
            const float dx = 100.f * horizon * other.velocity.cross(p.axis);
            if (std::min(x, x + dx) >= high + clearance || std::max(x, x + dx) <= low - clearance)
                continue;
            const float speed = other.velocity.dot(p.axis);
            if (y < 0) {
                if (samePass || (other.ambient && other.forward.dot(p.axis) > .8f && std::abs(x) < 150.f &&
                                 (!other.passing || other.spacing)))
                    continue;
                // A vehicle catching up from behind in the next lane.
                if (-y < 520.f + 100.f * horizon * std::max(0.f, speed - std::max(0.f, v.speed())))
                    return false;
            } else if (y < end + 100.f * horizon * std::max(0.f, -speed)) {
                // Require an actual space beyond the parked car, including
                // room for oncoming traffic, before committing to the pass.
                if (y < 620.f || speed < 2.f || y + speed * 100.f * horizon < end)
                    return false;
            }
        }
        return true;
    }
    static XY roadVertex(const Backend& cpu, uint32_t indices, uint32_t vertices, unsigned offset) {
        const auto index = get<uint16_t>(cpu, indices, 2 * offset);
        return {4.f * get<int16_t>(cpu, vertices, 6 * index),
                4.f * get<int16_t>(cpu, vertices, 6 * index + 2)};
    }
    // Navigation edges can span several lanes. Measure to the closest
    // point on the segment, including the height of a sloped road there.
    static bool nearEdge(const Backend& cpu, uint32_t indices, uint32_t vertices, unsigned face,
                         unsigned edge, Position spot, float radius, float height = 300.f) {
        auto vertex = [&](unsigned offset, Position& out) {
            uint16_t index{};
            std::array<int16_t, 3> v{};
            if (!cpu.tryRead(uint64_t(indices) + 2 * offset, &index, sizeof index) ||
                !cpu.tryRead(uint64_t(vertices) + 6 * index, &v, sizeof v))
                return false;
            out = {{4.f * v[0], 4.f * v[1]}, float(v[2])};
            return true;
        };
        Position a{}, b{};
        if (!vertex(face + edge, a) || !vertex(face + (edge + 1) % 3, b))
            return false;
        const XY along = b.xy - a.xy;
        const float length2 = along.squared();
        if (length2 < 1.f)
            return false;
        const XY delta = spot.xy - a.xy;
        const float t = std::clamp(delta.dot(along) / length2, 0.f, 1.f);
        return (delta - along * t).squared() <= radius * radius &&
               std::abs(spot.z - (a.z + (b.z - a.z) * t)) < height;
    }
    // A narrow triangle can describe only this direction of travel. To
    // cross its edge, require connected road triangles under the outer
    // wheels. Do not walk across an intersection, median or pavement.
    static bool connectedRoad(const Backend& cpu, uint32_t indices, uint32_t vertices, uint16_t triangle,
                              XY point) {
        const auto links = get(cpu, get(cpu, 0x6886bc), 3 * 4);
        for (unsigned step = 0; links && step < 6 && triangle < 0x5ffd; ++step) {
            const XY a = roadVertex(cpu, indices, vertices, triangle) - point;
            const XY b = roadVertex(cpu, indices, vertices, triangle + 1) - point;
            const XY c = roadVertex(cpu, indices, vertices, triangle + 2) - point;
            const float area = (b - a).cross(c - a);
            if (std::abs(area) < 1.f)
                return false;
            const float sign = area > 0 ? 1.f : -1.f;
            const float edges[]{sign * a.cross(b), sign * b.cross(c), sign * c.cross(a)};
            const auto edge = std::min_element(edges, edges + 3);
            if (*edge >= 0)
                return true;
            const auto stream = get(cpu, links, 4u * unsigned(edge - edges));
            const auto link = get<uint16_t>(cpu, stream, 2 * (triangle / 3));
            if ((link >> 13) != 3)
                return false;
            triangle = uint16_t((link & 8191) * 3);
        }
        return false;
    }
    // The road target lies on the transverse edge of a layer-3 triangle.
    // In the approach basis, positive distances are to the driver's right.
    // Reserve half a body and a small steering margin inside both kerbs.
    static bool borrowLane(const Backend& cpu, uint32_t nav, float along, float leftShift, float rightShift,
                           bool motorcycle, Pass& p) {
        const auto indices = get(cpu, get(cpu, 0x6856cc), 3 * 4);
        const auto vertices = get(cpu, 0x6856c8);
        const auto triangle = get<uint16_t>(cpu, nav, 0x52);
        float left = 0, right = 0;
        const float margin = motorcycle ? 80.f : carRoadMargin;
        if (indices && vertices && triangle < 0x5ffd && triangle % 3 == 0) {
            XY corner[3];
            for (unsigned i = 0; i < 3; ++i)
                corner[i] = roadVertex(cpu, indices, vertices, triangle + i) - p.goal;
            for (unsigned i = 0; i < 3; ++i) {
                const XY a = corner[i], b = corner[(i + 1) % 3];
                const float x = a.cross(p.axis), y = b.cross(p.axis);
                if (x * y >= 0 || std::abs(x - y) < 350.f || std::abs(x - y) > 2400.f ||
                    std::abs((b - a).dot(p.axis)) > .55f * std::abs(x - y) ||
                    std::abs(a.cross(b)) > 100.f * std::abs(x - y))
                    continue;
                left = -std::min(x, y) - margin;
                right = std::max(x, y) - margin;
                break;
            }
        }
        const bool known = left > 0 || right > 0;
        const bool nearExit = (p.goal - p.origin).dot(p.axis) < along + p.span + clearTail;
        const float side = (rightShift - leftShift) * .5f;
        const bool goLeft = known && std::abs(side) < 75.f ? left >= right : side >= 0;
        auto fit = [&](bool toLeft) {
            const float needed = toLeft ? leftShift : rightShift;
            // For a car mostly out of the lane a small correction is enough.
            // A fixed two-metre swerve can unnecessarily block both lanes.
            float shift = std::max({60.f, needed, std::abs(p.offset)});
            const float room = toLeft ? left : right;
            if (nearExit && (!known || shift > room))
                return false;
            if (known && shift > room) {
                const XY across{p.axis.y, -p.axis.x};
                const XY start =
                    p.origin + p.axis * along + across * ((toLeft ? -1.f : 1.f) * (shift + margin));
                if (!connectedRoad(cpu, indices, vertices, triangle, start) ||
                    (p.span && !connectedRoad(cpu, indices, vertices, triangle, start + p.axis * p.span)))
                    shift = room;
            }
            if (shift > 355.f || shift < needed - 30.f || shift < std::abs(p.offset))
                return false;
            p.offset = toLeft ? -shift : shift;
            return true;
        };
        return p.offset ? fit(p.offset < 0) : fit(goLeft) || (known && fit(!goLeft));
    }
    // Spaces can fill one at a time while we are passing. Extend the same
    // manoeuvre without moving its origin, narrowing it or changing sides.
    const Vehicle* planRow(const Backend& cpu, uint32_t nav, const Vehicle& v, const Vehicle* tail,
                           Pass& p) const {
        const float length = (p.goal - p.origin).dot(p.axis);
        const float end = (tail->pos.xy - p.origin).dot(p.axis);
        float first = end - p.span, last = end;
        const float side = (tail->pos.xy - p.origin).cross(p.axis);
        const auto width = [&](const Vehicle& other) {
            return v.motorcycle || other.motorcycle ? bikePassSpacing : carPassSpacing;
        };
        float left = width(*tail) - side, right = width(*tail) + side;
        // A gap has to fit our tail, the return arc, and a new run-up.
        // Bound the row relative to the first space, not the moving car.
        const float mergeGap = clearTail + 600.f + (v.motorcycle ? 800.f : 1100.f);
        constexpr float maxSpan = 4000.f;
        Pass plan = p;
        const float progress = (v.pos.xy - p.origin).dot(p.axis);
        for (unsigned i = 0; i < 4; ++i) {
            float next = last + mergeGap;
            const Vehicle* candidate = nullptr;
            for (const auto& other : lane) {
                if (!other.parked || std::abs(other.pos.z - v.pos.z) >= 300.f ||
                    std::abs(other.forward.dot(p.axis)) < .8f)
                    continue;
                const auto delta = other.pos.xy - p.origin;
                const float y = delta.dot(p.axis);
                const float x = delta.cross(p.axis);
                if (std::abs(x - side) >= 115.f)
                    continue;
                // The closer bay or a space in the middle can fill last.
                // Include it before the clearance check sees it as traffic.
                if (!i && p.offset && y > progress && y < end && y > end - p.span - mergeGap &&
                    end - y <= maxSpan) {
                    first = std::min(first, y);
                    left = std::max(left, width(other) - x);
                    right = std::max(right, width(other) + x);
                } else if (y > last + 100.f && y < next && y <= length) {
                    next = y;
                    candidate = &other;
                }
            }
            if (!candidate || next - first > maxSpan)
                break;
            tail = candidate;
            last = next;
            const float x = (tail->pos.xy - p.origin).cross(p.axis);
            left = std::max(left, width(*tail) - x);
            right = std::max(right, width(*tail) + x);
        }
        if (p.offset && p.obstacle == tail->id && std::abs(p.span - (last - first)) < 1.f &&
            (p.offset < 0 ? left : right) <= std::abs(p.offset) + 1.f)
            return tail;
        plan.obstacle = tail->id;
        plan.body = tail->body;
        plan.span = last - first;
        if (!borrowLane(cpu, nav, first, left, right, v.motorcycle, plan))
            return nullptr;
        plan.runup = (v.motorcycle ? 500.f : 650.f) + 1.9f * std::abs(plan.offset);
        if (!p.offset)
            plan.spacing = first < plan.runup - 45.f;
        p = plan;
        return tail;
    }
    bool passParked(Backend& cpu, const Vehicle& v, Driver& state, float dt, float wait,
                    wire::WorldStats& stats) const {
        auto& p = state.pass;
        state.retryPass = std::max(0.f, state.retryPass - dt);
        if (!v.cruising || v.priority || (!p.spacing && v.speed() < -.4f)) {
            p = {};
            return false;
        }
        const Vehicle* obstacle = nullptr;
        const bool entering = !p.obstacle;
        if (entering &&
            (!v.parkingNearby || state.route.next < state.route.count || v.recovering || state.retryPass))
            return false;
        const auto nav = get(cpu, get(cpu, v.id, 0x18), 0x30);
        if (get<uint16_t>(cpu, nav, 0x54) != 3) {
            p = {};
            return false;
        }
        if (entering) {
            const auto target = get<XY>(cpu, v.driver, 0x514);
            const auto goal = target - v.pos.xy;
            const float length = std::sqrt(goal.squared());
            if (!(length > 500.f && length < 50000.f && goal.dot(v.forward) > .94f * length))
                return false;
            const auto axis = goal * (1.f / length);
            // Look past a car already pulling out, but never pass an occupied
            // queue. Use the road heading rather than a turning front axle.
            float along = std::min(length, std::clamp(1600.f + 70.f * v.speed(), 1600.f, 2400.f));
            for (const auto& other : lane) {
                if (!other.parked || std::abs(other.pos.z - v.pos.z) >= 300.f ||
                    std::abs(other.forward.dot(axis)) < .8f)
                    continue;
                const auto d = other.pos.xy - v.pos.xy;
                const float y = d.dot(axis);
                const float clearance = v.motorcycle || other.motorcycle ? 165.f : 250.f;
                if (y >= 100.f && y < along && std::abs(d.cross(axis)) < clearance) {
                    obstacle = &other;
                    along = y;
                }
            }
            if (!obstacle ||
                (v.queue() && !v.ahead->passing && (v.ahead->pos.xy - v.pos.xy).dot(axis) < along))
                return false;
            p = {obstacle->id, obstacle->body, v.pos.xy, axis, target};
        } else {
            for (const auto& other : lane)
                if (other.id == p.obstacle && other.body == p.body && other.parked &&
                    std::abs(other.pos.z - v.pos.z) < 300.f) {
                    obstacle = &other;
                    break;
                }
            if (!obstacle || p.axis.dot(v.forward) < .65f) {
                p = {};
                return false;
            }
        }
        if (entering || v.parkingNearby) {
            if (const auto* tail = planRow(cpu, nav, v, obstacle, p))
                obstacle = tail;
            else if (entering) {
                p = {};
                return false;
            }
        }
        const float ahead = (obstacle->pos.xy - v.pos.xy).dot(p.axis);
        const float lateral = (v.pos.xy - p.origin).cross(p.axis);
        const bool returning = ahead < -clearTail;
        const float first = ahead - p.span;
        if ((returning && std::abs(lateral) < 22.f) || ahead < -1800.f || first > 2600.f) {
            p = {};
            return false;
        }
        if (wait > 0 || !passClear(v, p, ahead, lateral)) {
            const float room = first - p.runup;
            if (entering)
                p = {};
            if (!state.yielding)
                ++stats.yields;
            state.yielding = true;
            // Keep the steering run-up free and recheck as traffic clears.
            brake(cpu, v.id, std::max({.3f, wait, slowing(v.speed(), room)}));
            state.maneuver = {v.pos.xy};
            return true;
        }
        state.yielding = false;
        // Keep the original road axis and the same obstacle while the queue
        // opens. Measure steering room, rather than blindly reversing for a
        // fixed number of ticks. Stop completely before changing gear.
        if (p.spacing) {
            state.maneuver = {v.pos.xy};
            state.wheel = 0;
            if (first >= p.runup && v.speed() >= -.12f) {
                p.spacing = false;
            } else {
                p.backingTime += dt;
                if (p.backingTime > 9.f || (v.pos.xy - p.origin).squared() > 950.f * 950.f) {
                    p = {};
                    state.retryPass = 2.f;
                    brake(cpu, v.id);
                } else if (v.rearBlocked || first >= p.runup || v.speed() > .15f || v.speed() < -1.8f)
                    brake(cpu, v.id, .6f);
                else {
                    if (!p.reversing)
                        ++stats.reversals;
                    p.reversing = true;
                    control(cpu, v.id, true, false, 0.f, .34f);
                }
                return true;
            }
        }
        p.stalled = v.velocity.squared() < .25f ? p.stalled + dt : 0.f;
        if (p.stalled >= 2.f) {
            p = {};
            state.retryPass = 4.f;
            return false;
        }
        const XY right{p.axis.y, -p.axis.x};
        const float reach = returning ? 600.f : std::clamp(.48f * (first - 260.f), 300.f, 560.f);
        const XY aim = p.axis * reach + right * ((returning ? 0.f : p.offset) - lateral);
        const float angle = std::atan2(aim.cross(v.forward), aim.dot(v.forward));
        const float wheel = std::clamp(2.1f * angle, -1.f, 1.f);
        state.wheel += std::clamp(wheel - state.wheel, -4.f * dt, 4.f * dt);
        const float speed = v.speed();
        const float target = returning ? 6.f : 5.f;
        control(cpu, v.id, false, state.wheel >= 0, std::abs(state.wheel),
                std::clamp((target - speed) * .25f, 0.f, .48f));
        if (speed > target + .5f)
            brake(cpu, v.id, std::min(.65f, (speed - target) * .15f));
        state.maneuver = {v.pos.xy};
        return true;
    }
    static float followRoad(Backend& cpu, const Vehicle& v, Driver& state, float dt) {
        auto flags = get(cpu, v.id, 0x180);
        if (!v.cruising) {
            state.tracking = false;
            state.route = {};
            return 0;
        }
        const auto goal = get<XY>(cpu, v.driver, 0x514);
        const XY delta = goal - v.pos.xy;
        if (!(delta.squared() < 50000.f * 50000.f))
            return 0;
        // The stock avoidance routine sometimes requests reverse and
        // opposite full lock mid-turn while the car is still moving forward.
        // Coast through that transient. A real obstruction can still brake.
        if (flags & 8) {
            if (v.speed() < .35f || delta.dot(v.forward) <= 0)
                return 0;
            flags = (flags & ~8u) | 4u;
            put(cpu, v.id + 0x180, flags);
        }
        if (!state.tracking || (goal - state.target).squared() > 1.f) {
            state.start = state.tracking && (state.target - v.pos.xy).squared() < 1000.f * 1000.f
                              ? state.target
                              : v.pos.xy;
            state.target = goal;
            state.tracking = true;
        }
        const float speed = std::max(v.speed(), 0.f);
        if (speed > 3.f && std::abs(state.wheel) > .025f && state.steeringDistance < 5.f) {
            const float yaw = std::abs(get<float>(cpu, v.body, 0x48));
            if (yaw < 5.f) {
                state.steeringDistance += speed * std::abs(state.wheel) * dt;
                state.rotation += yaw * dt;
            }
        }
        const float look = 600.f + 25.f * std::min(10.f, speed);
        XY aim = delta;
        const auto segment = goal - state.start;
        const float length = std::sqrt(segment.squared());
        if (length > look) {
            const XY direction = segment * (1.f / length);
            // Track the near part of the lane even for a very distant goal.
            const float along = (v.pos.xy - state.start).dot(direction);
            aim = state.start + direction * std::clamp(along + look, 0.f, length) - v.pos.xy;
        }
        auto& route = state.route;
        float turnIn = 1.f;
        if (route.count) {
            const auto exit = route.exit - v.pos.xy;
            const float toExit = exit.dot(route.direction);
            if (toExit < -300.f || exit.squared() > 6000.f * 6000.f)
                route = {};
            else if (route.next < route.count && route.direction.dot(route.incoming) > .8f) {
                // Two parallel lanes can share a single intermediate
                // marker. Track our own entry-to-exit line through it, but
                // stay inside the navigator's five metre arrival radius.
                const auto line = route.exit - route.entry;
                const float span = line.squared();
                if (span > 100.f * 100.f) {
                    const float along = std::clamp((goal - route.entry).dot(line) / span, 0.f, 1.f);
                    const auto correction = route.entry + line * along - goal;
                    aim = delta + correction * (360.f / std::max(360.f, std::sqrt(correction.squared())));
                }
            } else if (route.next == route.count || exit.squared() < look * look) {
                const float reach = route.direction.dot(v.forward) < .65f ? 480.f : look;
                aim = exit + route.direction * std::clamp(reach - toExit, 0.f, reach);
                // A short right turn starts next to the kerb. Let the front
                // axle enter the intersection before pulling towards the exit.
                if (route.direction.cross(route.incoming) > .65f) {
                    const float before = (route.entry - v.pos.xy).dot(route.incoming);
                    const float start = state.wideTurn() ? 335.f : 190.f;
                    turnIn = std::clamp((start - before) / 180.f, 0.f, 1.f);
                    // The exit edge's normal can miss the road by over 20 degrees.
                    // Blend onto a confirmed outbound segment from 3 m before
                    // the edge to 1 m past it, even if its first marker is close.
                    if (route.next == route.count && length > 100.f &&
                        (goal - route.exit).dot(route.direction) > 100.f &&
                        segment.dot(route.direction) > .7f * length) {
                        const XY out = segment * (1.f / length);
                        const XY laneAim = delta + out * (look - delta.dot(out));
                        const float blend = std::clamp((300.f - toExit) / 400.f, 0.f, 1.f);
                        aim = aim + (laneAim - aim) * blend;
                    }
                }
            }
        }
        if (aim.squared() < 100.f)
            return 0;
        float angle = std::atan2(aim.cross(v.forward), aim.dot(v.forward));
        if (!route.count && delta.dot(v.forward) < 0 && delta.squared() < 500.f * 500.f)
            angle = 0; // do not chase a marker already under the rear axle
        const float wheel = route.steer(v, state.wideTurn(), std::clamp(angle * 1.85f, -1.f, 1.f) * turnIn);
        state.wheel += std::clamp(wheel - state.wheel, -4.f * dt, 4.f * dt);
        if (flags & 4) {
            put(cpu, v.id + 0x174, uint8_t(state.wheel >= 0));
            put(cpu, v.id + 0x178, std::abs(state.wheel));
        }
        // Reduce speed only for a real bend. Do not fight a native stop.
        const float bend = std::clamp((std::abs(angle) - .18f) * 1.5f, 0.f, 1.f);
        if (bend == 0 || !(flags & 1))
            return 0;
        const float excess = speed - (8.5f - 4.5f * bend);
        if (excess > -1.f)
            put(cpu, v.id + 0x18c, get<float>(cpu, v.id, 0x18c) * std::clamp(.4f - .5f * excess, 0.f, 1.f));
        return std::clamp((excess - .3f) * .12f, 0.f, .48f);
    }
    void update(Backend& cpu, const Vehicle& v, float dt, wire::WorldStats& stats) {
        ++stats.traffic;
        auto& state = actions[v.id];
        if (state.driver != v.driver || state.body != v.body || tick - state.seen > 1)
            state = {v.driver, v.body, tick, {v.pos.xy}};
        state.seen = tick;
        if (v.protectedCar()) {
            // A spectator beside the road is not an obstacle. The pass has
            // its own swept path test, including the space behind the car.
            if (v.playerNear && !(v.ahead && v.ahead->mine) && !v.recovering &&
                passParked(cpu, v, state, dt, conflict(v).immediate, stats))
                return;
            // A player standing on this corner must not disable curb
            // clearance. Only limit steering towards them. Leave the
            // original stop, brake and reverse decisions untouched.
            const auto route = state.route;
            if (v.cruising && route.turn && v.playerNear && !playerDriving &&
                (me.xy - v.pos.xy).cross(v.forward) * route.turn > 170.f &&
                (get(cpu, v.id, 0x180) & 12) == 4) {
                const float wheel =
                    get<float>(cpu, v.id, 0x178) * (get<uint8_t>(cpu, v.id, 0x174) ? 1.f : -1.f);
                const float limited = route.steer(v, state.wideTurn(), wheel);
                if (limited != wheel) {
                    put(cpu, v.id + 0x174, uint8_t(limited >= 0));
                    put(cpu, v.id + 0x178, std::abs(limited));
                }
            }
            state = {v.driver, v.body, tick, {v.pos.xy}};
            if (v.cruising)
                state.route = route;
            return;
        }
        auto& m = state.maneuver;
        if (v.priority || m.yieldTime > 0 || v.makeRoom || v.recovering)
            state.pass = {};
        // Only the ambient car can give way. Leave the mission driver's inputs intact.
        if (v.priority && m.yieldTime <= 0) {
            const XY f = v.priority->forward;
            XY side{f.y, -f.x};
            if ((v.pos.xy - v.priority->pos.xy).dot(side) < 0)
                side = side * (-1);
            m.back = side.dot(v.forward) < 0 || v.ahead == v.priority;
            if (m.back ? !v.rearBlocked && v.velocity.squared() < 25.f : !v.ahead) {
                m.heading = side + v.forward * (m.back ? -1.f : 1.f);
                m.yieldTime = .65f;
                m.reversing = m.stalled = m.retry = m.hold = 0;
                m.retire = false;
                ++stats.yields;
            }
        }
        if (m.yieldTime > 0) {
            m.yieldTime -= dt;
            if (!v.priority || (m.back ? v.rearBlocked : v.ahead != nullptr)) {
                m.yieldTime = 0;
                return;
            }
            const auto side = m.heading.cross(v.forward) / std::sqrt(m.heading.squared());
            control(cpu, v.id, m.back, side >= 0, std::min(.3f, std::abs(side)), .45f);
            return;
        }
        // A gap that just grew past the reverse threshold must stay open
        // while the leader changes gear and lets the other driver through.
        const bool holdGap =
            v.queue() &&
            (v.ahead->spacing || v.ahead->makeRoom || v.ahead->passing || v.ahead->stuck ||
             v.ahead->recovering) &&
            (v.ahead->pos.xy - v.pos.xy).dot(v.forward) < 1000.f + v.overhang() + v.ahead->overhang();
        if (v.makeRoom || m.makingRoom || holdGap) {
            const bool movingBack = m.makingRoom;
            m = {v.pos.xy};
            if (v.makeRoom && !v.rearBlocked && v.speed() < .5f &&
                v.velocity.squared() < (movingBack ? 4.f : .25f)) {
                if (!movingBack)
                    ++stats.reversals;
                m.makingRoom = true;
                control(cpu, v.id, true, false, 0.f, .4f);
            } else if (movingBack || v.speed() > .1f || v.pushing || holdGap)
                brake(cpu, v.id, .4f);
            return;
        }
        if (m.reversing > 0) {
            const float limit = m.hold > 0 ? 250.f : 180.f;
            if (v.rearBlocked || v.velocity.squared() >= 6.25f ||
                (v.pos.xy - m.origin).squared() > limit * limit) {
                m.reversing = 0;
                if (v.speed() < -.1f || m.hold > 0)
                    brake(cpu, v.id, .5f);
                return;
            }
            m.stalled += dt;
            m.reversing -= dt;
            control(cpu, v.id, true, false, 0.f, std::clamp(.45f + .16f * v.speed(), .08f, .45f));
            return;
        }
        if (m.hold > 0) {
            // Don't immediately drive back into the same gap. Release early
            // once the crossing is empty, after coming out of reverse.
            m.stalled += dt;
            m.hold -= dt;
            if (v.speed() < -.1f || (v.ahead && !v.queue())) {
                brake(cpu, v.id, .5f);
                return;
            }
            m = {v.pos.xy};
        }
        const auto traffic = conflict(v);
        if (passParked(cpu, v, state, dt, traffic.immediate, stats))
            return;
        const float corner = followRoad(cpu, v, state, dt);
        const float wait = std::max(traffic.immediate, traffic.following);
        if (wait > 0 && !state.yielding)
            ++stats.yields;
        state.yielding = wait > 0;
        // Ramp anticipatory braking separately so it never delays an
        // emergency stop, a crossing yield or a bend.
        const float demand = std::max(corner, traffic.immediate);
        const float urgent = std::min(demand, state.pressure + (demand >= .9f ? 12.f : 4.f) * dt);
        const float gradual = std::min(traffic.following, state.pressure + .65f * dt);
        state.pressure = std::max(gradual, urgent);
        if (state.pressure > 0 && !(get(cpu, v.id, 0x180) & 8))
            brake(cpu, v.id, state.pressure);
        else if (traffic.throttle < 1.f && v.pushing && !(get(cpu, v.id, 0x180) & (2u | 8u)))
            put(cpu, v.id + 0x18c, get<float>(cpu, v.id, 0x18c) * traffic.throttle);

        // A car pushing against a static obstruction during a turn also
        // needs room, even if no other car is in its forward corridor.
        const bool pinned = v.close() && v.ahead->velocity.squared() < .25f;
        const bool atCorner = state.route.turn && (state.route.corner - v.pos.xy).squared() < 400.f * 400.f;
        // Once the followers start making room they can leave the rear
        // scan. Keep counting while the leader still pushes without moving.
        const bool blockingQueue =
            !v.ahead && (m.stalled >= 2.f || (v.rear && v.rear->ahead == &v && v.rear->queue()));
        // A pinned driver can alternate between drive and reverse every
        // few frames. A brief change of gear is not forward progress.
        const float travel = (v.pos.xy - m.origin).squared();
        const bool rocking = blockingQueue && m.stalled > 0 && travel < 50.f * 50.f;
        const bool driving = v.pushing || (rocking && (get(cpu, v.id, 0x180) & 8));
        const bool wedged =
            v.cruising && driving && wait == 0 && (std::abs(state.wheel) > .25f || atCorner || blockingQueue);
        if ((!pinned && !wedged) || v.queue() || !v.canBackOut() ||
            v.velocity.squared() >= (rocking ? 1.f : .25f) || travel > 400.f * 400.f) {
            m = {v.pos.xy};
            return;
        }
        m.stalled += dt;
        m.retire =
            m.stalled > 9.f && havePlayer && (me.xy - v.pos.xy).squared() > 3000.f * 3000.f && m.retry > 0;
        // Two stopped drivers facing each other have no leader to follow.
        // Resolve that case sooner than an unconfirmed obstruction.
        const bool locked = pinned && v.mutual();
        if (!m.retire && m.stalled >= m.retry + (locked ? 1.5f : 3.5f) && !v.rearBlocked &&
            v.velocity.squared() < .25f) {
            if (atCorner && wedged) {
                // A straight back-out followed by the same steering input
                // can pin the car to the same post on every retry.
                state.route.extraClearance = std::min(60.f, state.route.extraClearance + 35.f);
                state.wheel = 0;
            }
            m.origin = v.pos.xy;
            m.reversing = locked ? 1.8f : .95f;
            m.hold = pinned && v.cruising && v.ahead->ambient ? 1.5f : 0.f;
            m.retry = m.stalled + m.reversing;
            ++stats.reversals;
        }
    }

    // Check both ends of the street, irrespective of driving direction.
    // A short road piece or the diagonal of a quad can separate the marker
    // from the actual junction edge. Only visit nearby, connected faces.
    static bool nearParkingJunction(const Backend& cpu, uint32_t marker, bool limo, Position spot) {
        const auto layer = get<uint8_t>(cpu, marker);
        if (layer == 6)
            return true;
        if (!marker || (layer != 3 && layer > 1))
            return false;
        const auto triangle = get<uint16_t>(cpu, marker, 2);
        const auto tables = get(cpu, 0x6856cc), vertices = get(cpu, 0x6856c8);
        const auto neighbours = get(cpu, 0x6886bc);
        if (!tables || !vertices || !neighbours || triangle >= 0x5ffd || triangle % 3)
            return false;
        // Keep off-street spaces unless they immediately adjoin the corner.
        const float radius = layer == 3 ? (limo ? 2500.f : 1500.f) : (limo ? 1000.f : 600.f);
        std::array<uint16_t, 32> faces{uint16_t((layer << 13) | (triangle / 3))};
        unsigned count = 1;
        for (unsigned k = 0; k < count; ++k) {
            const auto current = faces[k] >> 13;
            const unsigned index = faces[k] & 8191;
            const auto indices = get(cpu, tables, 4 * current), links = get(cpu, neighbours, 4 * current);
            if (!indices || !links)
                continue;
            for (unsigned edge = 0; edge < 3; ++edge) {
                const auto stream = get(cpu, links, 4 * edge);
                uint16_t link{};
                if (!stream || !cpu.tryRead(uint64_t(stream) + 2 * index, &link, sizeof link) ||
                    (link & 8191) == 8191)
                    continue;
                const auto next = link >> 13;
                if (next != 6 && next != 3 && !(current <= 1 && next <= 1))
                    continue;
                const auto end = faces.begin() + count;
                if (std::find(faces.begin(), end, link) != end ||
                    !nearEdge(cpu, indices, vertices, 3 * index, edge, spot, radius))
                    continue;
                if (next == 6)
                    return true;
                if (count < faces.size())
                    faces[count++] = link;
            }
        }
        return false;
    }
    struct ParkingSpace {
        uint32_t indices, vertices, links;
        unsigned triangle, layer;
        Position spot;
        XY axis;

        uint16_t link(const Backend& cpu, unsigned face, unsigned edge) const {
            const auto stream = get(cpu, links, 4 * edge);
            uint16_t value{};
            if (!stream || !cpu.tryRead(uint64_t(stream) + 2 * (face / 3), &value, sizeof value))
                return 0xffff;
            return value;
        }
        // Walk a ray from the original marker. A face shared with the
        // previous step cannot be selected a second time.
        unsigned crossSection(const Backend& cpu, unsigned face, XY across, float& distance,
                              XY (&corners)[3]) const {
            for (unsigned i = 0; i < 3; ++i)
                corners[i] = roadVertex(cpu, indices, vertices, face + i);
            unsigned edge = 3;
            for (unsigned i = 0; i < 3; ++i) {
                const XY a = corners[i] - spot.xy;
                const XY side = corners[(i + 1) % 3] - corners[i];
                const float det = across.cross(side);
                if (std::abs(det) < .01f)
                    continue;
                const float t = a.cross(across) / det;
                const float hit = a.cross(side) / det;
                if (t >= 0 && t <= 1 && hit > distance) {
                    edge = i;
                    distance = hit;
                }
            }
            return edge;
        }
    };
    static bool readParkingSpace(const Backend& cpu, uint32_t marker, ParkingSpace& space) {
        const auto layer = get<uint8_t>(cpu, marker);
        if (!marker || (layer > 1 && layer != 3))
            return false;
        const auto triangle = get<uint16_t>(cpu, marker, 2);
        const auto indices = get(cpu, get(cpu, 0x6856cc), layer * 4);
        const auto vertices = get(cpu, 0x6856c8);
        const auto links = get(cpu, get(cpu, 0x6886bc), layer * 4);
        if (!indices || !vertices || !links || triangle >= 0x5ffd || triangle % 3)
            return false;
        // At the first setter the scene node has no world transform yet.
        // Read the upright marker's rotation and original ground height.
        const auto spot = get<Position>(cpu, marker, 8);
        const auto [qx, qy, qz, qw] = get<std::array<float, 4>>(cpu, marker, 0x14);
        const XY axis{-2.f * qz * qw, 2.f * qz * qz - 1.f};
        if (!(qx * qx + qy * qy < .001f && std::abs(qz * qz + qw * qw - 1.f) < .001f &&
              spot.xy.squared() < 1.e13f && std::isfinite(spot.z)))
            return false;
        space = {indices, vertices, links, triangle, layer, spot, axis};
        return true;
    }
    // Storefront slots are typically on layer 0, with a strip of layer 1
    // between them and the road. Find the actual curb on either side, never
    // crossing a wall, a junction, another road or a break in the graph.
    static XY vergeCentre(const Backend& cpu, const ParkingSpace& space, float halfLength) {
        XY result = space.spot.xy;
        float nearest = 600.f;
        for (float side : {-1.f, 1.f}) {
            const XY across{side * space.axis.y, -side * space.axis.x};
            auto part = space;
            float distance = 0;
            for (unsigned step = 0; step < 12; ++step) {
                XY corners[3];
                const auto edge = part.crossSection(cpu, part.triangle, across, distance, corners);
                if (edge == 3 || distance >= nearest)
                    break;
                const auto link = part.link(cpu, part.triangle, edge);
                const unsigned layer = link >> 13;
                if ((link & 8191) == 8191 || !nearEdge(cpu, part.indices, part.vertices, part.triangle, edge,
                                                       part.spot, nearest, 85.f))
                    break;
                if (layer == 3) {
                    const XY along = corners[(edge + 1) % 3] - corners[edge];
                    const float length = std::sqrt(along.squared());
                    if (length < 2 * halfLength)
                        break;
                    const XY tangent = along * (1.f / length);
                    const float skew = std::abs(tangent.cross(space.axis));
                    const float at = (space.spot.xy - corners[edge]).dot(tangent);
                    if (skew > .20f || at < halfLength || at > length - halfLength)
                        break;
                    // Keep the whole body on the verge, including the
                    // projected overhang of a slightly angled long car.
                    const float inset = (130.f + halfLength * skew) / std::abs(across.cross(tangent));
                    result = space.spot.xy + across * std::clamp(distance - inset, 0.f, 280.f);
                    nearest = distance;
                    break;
                }
                if (layer > 1)
                    break;
                part.indices = get(cpu, get(cpu, 0x6856cc), layer * 4);
                part.links = get(cpu, get(cpu, 0x6886bc), layer * 4);
                if (!part.indices || !part.links)
                    break;
                part.triangle = (link & 8191) * 3;
            }
        }
        return result;
    }
    bool vergeOccupied(const ParkingSpace& space, XY centre, uint32_t id, float halfLength) const {
        auto close = [&](Position p, float length, float width) {
            const XY delta = p.xy - centre;
            return std::abs(p.z - space.spot.z) < 300.f && std::abs(delta.dot(space.axis)) < length &&
                   std::abs(delta.cross(space.axis)) < width;
        };
        if (havePlayer &&
            close(me, halfLength + (playerDriving ? 330.f : 90.f), playerDriving ? 250.f : 170.f))
            return true;
        for (const auto& other : lane)
            if (other.id && other.id != id &&
                close(other.pos, halfLength + (other.limo ? 550.f : 330.f), 250.f))
                return true;
        return false;
    }
    // Preview the same adjustment during selection and placement. Look for
    // the long edge adjoining a verge (layer 0 or 1) on either half of the
    // road quad, never the diagonal or the entrance to a junction.
    XY parkingCentre(const Backend& cpu, const ParkingSpace& space, uint32_t id) const {
        const auto& [indices, vertices, links, triangle, layer, spot, axis] = space;
        std::array<unsigned, 4> faces{triangle};
        unsigned count = 1;
        for (unsigned k = 0; k < count; ++k) {
            const auto face = faces[k];
            for (unsigned edge = 0; edge < 3; ++edge) {
                const auto link = space.link(cpu, face, edge);
                if ((link & 8191) == 8191)
                    continue;
                if (!k && (link >> 13) == 3)
                    faces[count++] = (link & 8191) * 3;
                if ((link >> 13) > 1)
                    continue;
                const XY a = roadVertex(cpu, indices, vertices, face + edge);
                const XY along = roadVertex(cpu, indices, vertices, face + (edge + 1) % 3) - a;
                const float length = std::sqrt(along.squared());
                if (length < 600.f)
                    continue;
                const XY tangent = along * (1.f / length);
                const float skew = std::abs(tangent.cross(axis));
                const float at = (spot.xy - a).dot(tangent);
                if (skew > .12f || at < 0 || at > length)
                    continue;
                const auto inside = roadVertex(cpu, indices, vertices, face + (edge + 2) % 3) - a;
                XY inward{tangent.y, -tangent.x};
                if (inward.dot(inside) < 0)
                    inward = inward * -1.f;
                const float inset = (spot.xy - a).dot(inward);
                // Keep the centre on the road, allowing for the front and
                // rear of slightly angled cars. Leave already close spots alone.
                const float shift = std::min(30.f, inset - (65.f + parkedHalfLength * skew));
                if (shift <= 0 || inset > 200.f || inward.dot(inside) < 250.f)
                    continue;
                const auto adjusted = spot.xy - inward * shift;
                for (const auto& other : lane) {
                    const XY d = other.pos.xy - adjusted;
                    if (other.id && other.id != id && std::abs(other.pos.z - spot.z) < 300.f &&
                        std::abs(d.dot(tangent)) < 550.f && std::abs(d.cross(tangent)) < 250.f)
                        return spot.xy;
                }
                return adjusted;
            }
        }
        return spot.xy;
    }
    // A shared edge separates opposing traffic only when both faces forbid
    // crossing it and route drivers towards opposite ends. Each triangle
    // lists the common edge in reverse order relative to its neighbour.
    static bool opposingTraffic(const Backend& cpu, const ParkingSpace& space, uint32_t rules, unsigned face,
                                unsigned edge, unsigned next) {
        auto outlet = [&](unsigned triangle, unsigned side) {
            const unsigned flags = get<uint8_t>(cpu, rules, triangle / 3);
            auto open = [&](unsigned e) { return e + 1 != (flags & 3) && e + 1 != ((flags >> 2) & 3); };
            if (open(side))
                return 0;
            return int(open((side + 1) % 3)) - int(open((side + 2) % 3));
        };
        const int direction = outlet(face, edge);
        if (!direction)
            return false;
        for (unsigned i = 0; i < 3; ++i)
            if (space.link(cpu, next, i) == (0x6000 | (face / 3)))
                return outlet(next, i) == direction;
        return false;
    }
    // A second parked car can pinch the oncoming lane. Ignore moving queues,
    // cars beyond the far curb, and parking on another level.
    bool oncomingBlocked(Position centre, float halfLength, XY divider, XY normal, float width) const {
        if (width < 2 * carRoadMargin)
            return true;
        for (const auto& other : lane) {
            if (!other.parked || std::abs(other.pos.z - centre.z) >= 300.f)
                continue;
            const float side = (other.pos.xy - divider).dot(normal);
            if (side <= 0 || side > width)
                continue;
            const float length = other.limo ? limoHalfLength : parkedHalfLength;
            if (std::abs((other.pos.xy - centre.xy).cross(normal)) > halfLength + length + clearTail)
                continue;
            const float room = side - length * std::abs(other.forward.dot(normal));
            if (room < (other.motorcycle ? bikePassSpacing : carPassSpacing) + carRoadMargin)
                return true;
        }
        return false;
    }
    // Walk a cross-section through connected road triangles, never across
    // a median or junction. Use the original point to stay on its recorded
    // triangle, but measure the available room from the final parking centre.
    bool narrowRoad(const Backend& cpu, const ParkingSpace& space, uint32_t rules, XY centre, XY across,
                    float halfLength) const {
        unsigned face = space.triangle;
        float distance = 0;
        XY divider{}, normal{};
        for (unsigned step = 0; step < 12; ++step) {
            XY corners[3];
            const unsigned edge = space.crossSection(cpu, face, across, distance, corners);
            if (edge == 3)
                return false;
            const auto link = space.link(cpu, face, edge);
            if ((link & 8191) == 8191)
                return false;
            if ((link >> 13) != 3) {
                if (!normal.squared() || (link >> 13) > 1)
                    return false;
                const float farWidth = (space.spot.xy + across * distance - divider).dot(normal);
                return oncomingBlocked({centre, space.spot.z}, halfLength, divider, normal, farWidth);
            }
            const unsigned next = (link & 8191) * 3;
            if (!normal.squared() && opposingTraffic(cpu, space, rules, face, edge, next)) {
                const XY along = corners[(edge + 1) % 3] - corners[edge];
                const float length = std::sqrt(along.squared());
                if (length < 1.f || std::abs(along.dot(space.axis)) < .75f * length ||
                    !nearEdge(cpu, space.indices, space.vertices, face, edge, space.spot, 3000.f))
                    return false;
                divider = corners[edge];
                normal = {-along.y / length, along.x / length};
                if (normal.dot(across) < 0)
                    normal = normal * -1.f;
                // Match planRow and borrowLane: the passing car's centre
                // needs clearance from the parked car AND from the divider.
                const float room =
                    (divider - centre).dot(normal) - halfLength * std::abs(space.axis.dot(normal));
                if (room < carPassSpacing + carRoadMargin)
                    return true;
            }
            face = next;
        }
        return false;
    }

  public:
    static constexpr uint32_t limoType = 142;
    bool parkingBlocked(const Backend& cpu, uint32_t marker, bool limo) const {
        if (nearParkingJunction(cpu, marker, limo, get<Position>(cpu, marker, 8)))
            return true;
        ParkingSpace space{};
        if (!readParkingSpace(cpu, marker, space))
            return false;
        const float halfLength = limo ? limoHalfLength : parkedHalfLength;
        if (space.layer != 3) {
            const auto centre = vergeCentre(cpu, space, halfLength);
            return (centre - space.spot.xy).squared() > 0 &&
                   (vergeOccupied(space, centre, 0, halfLength) ||
                    nearParkingJunction(cpu, marker, limo, {centre, space.spot.z}));
        }
        const auto rules = get(cpu, get(cpu, 0x6886d0), 3 * 4);
        if (!rules)
            return false;
        const auto centre = parkingCentre(cpu, space, 0);
        const XY across{-space.axis.y, space.axis.x};
        return narrowRoad(cpu, space, rules, centre, across, halfLength) ||
               narrowRoad(cpu, space, rules, centre, across * -1.f, halfLength);
    }
    void placeParked(Backend& cpu, uint32_t id, uint32_t marker, uint32_t local) const {
        ParkingSpace space{};
        if (!road(cpu, id) || get(cpu, id, 0x2a8) != 17 || get(cpu, id, 0x280) ||
            (get(cpu, id, 0x180) & scripted) || id == get(cpu, hero(cpu), 0x558) ||
            !readParkingSpace(cpu, marker, space) || !((get<XY>(cpu, local) - space.spot.xy).squared() < 1.f))
            return;
        const bool limo = get<uint8_t>(cpu, id, 0x24) == limoType;
        const auto halfLength = limo ? limoHalfLength : parkedHalfLength;
        const auto adjusted =
            space.layer == 3 ? parkingCentre(cpu, space, id) : vergeCentre(cpu, space, halfLength);
        if (space.layer != 3 && (vergeOccupied(space, adjusted, id, halfLength) ||
                                 nearParkingJunction(cpu, marker, limo, {adjusted, space.spot.z})))
            return;
        if ((adjusted - space.spot.xy).squared() > 0)
            put(cpu, local, adjusted);
    }
    uint32_t route(Backend& cpu, uint32_t bp, uint32_t seed) {
        // Only the road-driver call in 0x65c62 uses this stack layout.
        if (get(cpu, bp, 4) != 0x65cd1 || get(cpu, bp, 16) || get(cpu, bp, 20) != 1 || seed > 2)
            return seed;
        const auto owner = get(cpu, bp, 12);
        const auto nav = get(cpu, owner, 0x30);
        const auto layer = get<uint16_t>(cpu, nav, 0x54);
        if (!nav || (layer != 6 && layer != 3))
            return seed;
        for (const auto& v : lane) {
            if (!v.ambient || get(cpu, v.id, 0x18) != owner || get(cpu, v.id, 0x280) != v.driver ||
                !civilian(cpu, v.id, v.driver, hero(cpu)) || !cruising(cpu, v.driver))
                continue;
            auto it = actions.find(v.id);
            if (it == actions.end() || it->second.driver != v.driver || it->second.body != v.body)
                return seed;
            auto& r = it->second.route;
            const auto triangle = get<uint16_t>(cpu, nav, 0x52);
            if (layer == 3 && (!r.count || r.next != r.count))
                return seed;
            if (layer == 3 || r.next >= r.count || r.steps[r.next].triangle != triangle) {
                Junction j{cpu,
                           v,
                           lane,
                           it->second.wideTurn(),
                           get(cpu, get(cpu, 0x6886bc), layer * 4),
                           get(cpu, get(cpu, 0x6886d0), layer * 4),
                           get(cpu, get(cpu, 0x6856cc), layer * 4),
                           get(cpu, 0x6856c8)};
                const auto number = get<uint16_t>(cpu, nav, 0x56);
                if (!j.links || !j.rules || !j.indices || !j.vertices || number < 1 || number > 3)
                    return seed;
                if (layer == 3) {
                    if (get<uint8_t>(cpu, j.rules, triangle / 3) & 0x30)
                        return seed;
                    j.continuation = r.direction;
                }
                j.visit(triangle, get<uint16_t>(cpu, bp - 0x4c), number, 0, seed);
                if (layer == 3)
                    return j.best.count ? j.best.steps[0].edge : seed;
                r = j.best;
                r.entry = it->second.tracking ? it->second.target : v.pos.xy;
                r.incoming = v.forward;
                // On a long crossing the inner end of the exit can be a
                // centre divider. Only guard a corner adjoining our entry.
                if ((r.corner - r.entry).squared() > 600.f * 600.f)
                    r.turn = 0;
            }
            if (r.next >= r.count)
                return seed;
            // A one-lane intermediate triangle clamps +56 to one. Restore
            // the actual entry lane only where the chosen exit has room.
            const auto edge = r.steps[r.next++].edge;
            if (r.next == r.count && r.exitLane > 1)
                put(cpu, nav + 0x56, r.exitLane);
            return edge;
        }
        return seed;
    }
    enum class Approach { normal, coast, arrived };
    Approach approach(const Backend& cpu, uint32_t driver) const {
        const auto id = get(cpu, driver, 0x558);
        // The stock arrival handler itself checks 0x688d1c. Do not coast
        // past a stop when it cannot yet consume the arrival event.
        if (!id || get(cpu, 0x688d1c) || !civilian(cpu, id, driver, hero(cpu)) ||
            get(cpu, id, 0x280) != driver || !cruising(cpu, driver) || !get<uint8_t>(cpu, driver, 0x450) ||
            get(cpu, driver, 0x53c) != 250000)
            return Approach::normal;
        for (const auto& v : lane) {
            if (v.id != id || v.driver != driver || v.body != get(cpu, id, 0x250))
                continue;
            if (v.protectedCar() || v.priority || v.recovering || v.speed() < .5f ||
                conflict(v).immediate > .65f)
                return Approach::normal;
            const auto d = get<XY>(cpu, driver, 0x514) - v.pos.xy;
            if (d.dot(v.forward) <= 0 || d.squared() > 2000000.f || std::abs(d.cross(v.forward)) > 280.f)
                return Approach::normal;
            return d.squared() < 600.f * 600.f ? Approach::arrived : Approach::coast;
        }
        return Approach::normal;
    }
    void reset() {
        lane.clear();
        actions.clear();
        departingDrivers.clear();
        havePlayer = false;
    }
    static void steer(Backend& cpu, uint32_t sp, uint32_t id, wire::WorldStats& stats) {
        const auto driver = cpu.reg(Reg::edi), bp = cpu.reg(Reg::ebp);
        const auto who = hero(cpu);
        if (!driver || !id || driver == who || get(cpu, driver, 0x558) != id || !road(cpu, id) ||
            id == get(cpu, who, 0x558))
            return;
        // The original function just fetched the driver's position and
        // forward vector. Reuse its stack locals, even on the near-point branch.
        const auto delta = get<XY>(cpu, driver, 0x514) - get<XY>(cpu, bp - 0x48);
        const auto f = get<XY>(cpu, bp - 0x38);
        if (!(f.squared() > 1.e-8f && std::isfinite(f.squared()) && std::isfinite(delta.squared())))
            return;
        const float cross = delta.cross(f);
        const float angle = std::abs(std::atan2(cross, delta.dot(f)));
        const float magnitude =
            delta.squared() < .1f ? 0.f : std::min(1.f, angle * 2.f / std::numbers::pi_v<float>);
        put(cpu, sp + 8, uint32_t(cross >= 0));
        put(cpu, sp + 12, magnitude);
        ++stats.steer;
    }
    void step(Backend& cpu, uint32_t id, float dt, bool racing, wire::WorldStats& stats) {
        if (racing) {
            reset();
            return;
        }
        const auto index = cpu.reg(Reg::edi);
        if (!index)
            sample(cpu);
        if (index >= lane.size() || !(dt > 0 && dt <= .1f))
            return;
        const auto& v = lane[index];
        if (v.id == id && v.ambient && get(cpu, id, 0x280) == v.driver &&
            civilian(cpu, id, v.driver, hero(cpu)))
            update(cpu, v, dt, stats);
    }
    bool blocked(const Backend& cpu, uint32_t loc) const {
        Position p{};
        if (!loc || !cpu.tryRead(uint64_t(loc) + 8, &p, sizeof p))
            return false;
        for (const auto& v : lane) {
            if (!v.id || !v.driver || !v.body || std::abs(v.pos.z - p.z) >= 300.f)
                continue;
            const XY d = v.pos.xy - p.xy;
            // Keep the larger exclusion around a slow queue. At cruising
            // speed, avoid inserting cars bumper-to-bumper in the same lane.
            if ((v.velocity.squared() < 25.f && d.squared() < 1200.f * 1200.f) ||
                (d.squared() < 1000.f * 1000.f && std::abs(d.cross(v.forward)) < sameLane))
                return true;
        }
        return false;
    }
    bool retire(const Backend& cpu, uint32_t id) {
        if (auto it = departingDrivers.find(id); it != departingDrivers.end()) {
            // Removal of a car can detach its driver at the old spawn point.
            // Only finish the recorded pair, via the world's own iterator.
            const auto who = hero(cpu);
            Position p{}, viewer{};
            if (!who || id == who || get(cpu, id, 0x10) != it->second || !cruising(cpu, id) ||
                get(cpu, id, 0x558) || (get(cpu, id, 0x584) & 4) || !position(cpu, id, p)) {
                departingDrivers.erase(it);
                return false;
            }
            const auto occupied = get(cpu, who, 0x558);
            return position(cpu, occupied ? occupied : who, viewer) &&
                   (p.xy - viewer.xy).squared() > 3000.f * 3000.f;
        }
        const auto it = actions.find(id);
        if (it == actions.end() || !it->second.maneuver.retire || tick != it->second.seen)
            return false;
        const auto& m = it->second;
        const auto who = hero(cpu);
        const auto occupied = get(cpu, who, 0x558);
        Position current{}, playerPosition{};
        return who && road(cpu, id) && m.driver == get(cpu, id, 0x280) && m.body == get(cpu, id, 0x250) &&
               civilian(cpu, id, m.driver, who) && position(cpu, id, current) &&
               position(cpu, occupied ? occupied : who, playerPosition) &&
               (current.xy - playerPosition.xy).squared() > 3000.f * 3000.f &&
               (current.xy - m.maneuver.origin).squared() <= 400.f * 400.f &&
               get<XY>(cpu, m.body, 0x40).squared() < .25f;
    }
    void removed(const Backend& cpu, uint32_t id) {
        const auto it = actions.find(id);
        if (it != actions.end()) {
            const auto driver = it->second.driver;
            if (road(cpu, id) && driver == get(cpu, id, 0x280) && it->second.body == get(cpu, id, 0x250) &&
                civilian(cpu, id, driver, hero(cpu)) && cruising(cpu, driver))
                departingDrivers[driver] = get(cpu, driver, 0x10);
        }
        forget(id);
    }
    void forget(uint32_t id) {
        actions.erase(id);
        departingDrivers.erase(id);
    }
};
} // namespace guest
