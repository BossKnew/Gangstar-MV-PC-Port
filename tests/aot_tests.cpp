#include "aot/backend.hpp"
#include "aot/camera.hpp"
#include "aot/glyphs.hpp"
#include "aot/world.hpp"
#include <bit>
#include <cstdio>
#include <initializer_list>
#include <string_view>

using namespace guest;
namespace {
void expect(bool ok, const char* what) {
    if (!ok)
        throw std::runtime_error(what);
}
template <class F> void reject(F f, std::string_view why) {
    try {
        f();
    } catch (const std::runtime_error& e) {
        if (std::string_view(e.what()).find(why) != std::string_view::npos)
            return;
        throw;
    }
    throw std::runtime_error("missing AOT failure");
}

void testGlyphs() {
    const auto hd = TextScale::forDisplay({1920, 1080});
    const auto uhd = TextScale::forDisplay({3840, 2160});
    expect(TextScale::forDisplay({640, 480}) == TextScale{} && hd.extent(1024) == 1536 &&
               TextScale::forDisplay({2560, 1440}).extent(1024) == 2048 && uhd.extent(1024) == 3072,
           "display density");
    expect(TextScale::forDisplay({1366, 768}).extent(16) == 18 && TextScale::forDisplay({4096, 2160}) == uhd,
           "tile alignment and density limit");

    Backend cpu;
    GlyphCache cache;
    cache.initialize(cpu);
    cpu.seal();
    constexpr unsigned sp = stack + 4096, fp = sp + 0x248, sheet = heap + 4096;
    constexpr unsigned slot = sheet + 16 * 1024 + 32;
    auto put = [&](unsigned addr, unsigned n) { cpu.write(addr, &n, 4); };
    auto get = [&](unsigned addr) {
        unsigned n;
        cpu.read(addr, &n, 4);
        return n;
    };
    auto gate = [&](unsigned pc) {
        cpu.set(Reg::esp, sp);
        const auto exit = cpu.run(pc, 10);
        expect(exit.why == Stop::import && exit.pc == external + 5 * gap, "glyph import");
        return cache.dispatch(cpu, true);
    };
    cpu.set(Reg::ebp, fp);
    put(fp + 8, heap);
    put(heap + 0x38, 1);
    put(fp - 0x1fc, std::bit_cast<unsigned>(1.f));
    put(fp - 0x1bc, sheet);
    auto begin = [&] {
        put(sp + 8, 27);
        expect(gate(0x285dca) == 0x1f0630 && get(sp + 8) == 81, "high resolution face");
    };
    auto finish = [&](bool ok) {
        cpu.set(Reg::eax, ok);
        expect(gate(0x286bca) == 0x285da4 && cpu.reg(Reg::esp) == sp &&
                   get(fp - 0x1fc) == std::bit_cast<unsigned>(1.f),
               "restore original face scale and stack");
        put(sp + 8, 27);
        expect(gate(0x285dca) == 0x1f0630 && get(sp + 8) == 27, "original metrics");
        put(fp - 0x1c, 3);
        put(fp - 0x20, 3);
        expect(gate(0x285ea5) == 0x30ce30, "allocate only the logical glyph");
        put(fp - 0x1c, 16);
        put(fp - 0x20, 16);
        put(fp - 0x1ac, slot);
        put(fp - 0x1a8, 1024);
        cpu.fill(slot, 77, 2);
        cpu.fill(slot + 1024, 77, 2);
        cpu.set(Reg::eax, 1);
        expect(gate(0x286bca) == 0x286bd0 && cpu.reg(Reg::esp) == fp - 12, "glyph epilogue");
    };
    begin();
    put(fp - 0x1c, 7);
    put(fp - 0x20, 7);
    expect(gate(0x285ea5) == 0x286869 && get(fp - 0x1c) == 16, "private tile");
    const auto tmp = get(fp - 0x1ac);
    for (unsigned y = 0; y < 6; ++y)
        cpu.fill(tmp + y * 1024, 255, 3);
    finish(true);
    expect(cache.owns(sheet, 1024, 1024) && !cache.owns(sheet, 512, 512) &&
               !cache.owns(sheet + 1, 1024, 1024),
           "identify only the glyph page");
    auto row = [&](TextScale scale) {
        return cache.pixels(scale).subspan(scale.extent(16) * scale.extent(1024) + scale.extent(32));
    };
    expect(row(uhd)[2] == 255 && row(uhd)[3] == 0 && row(uhd)[6] == 0, "high density glyph and gutter");
    expect(row(hd)[0] == 255 && row(hd)[1] == 128 && row(hd)[2] == 0, "fractional coverage");
    expect(row(uhd)[2] == 255 && row(uhd)[3] == 0 && get(slot) == 0x4d4d, "lossless resize");
    begin();
    finish(false);
    expect(row(uhd)[0] == 77 && row(hd)[1] == 77, "reused cell falls back to the new original mask");
}

// Exercise the actual translated call sites with deterministic positions.
// The opening mission rarely contains a stationary head-on jam or a chase.
void testTraffic() {
    Backend cpu;
    for (uint32_t page : {0x5f4000, 0x63e000, 0x656000, 0x685000, 0x688000, 0x689000, 0x68a000, 0x949000})
        cpu.map(page, gap, readable | writable);
    ActorFades fades;
    WorldSettings world(fades);
    world.initialize(cpu);
    cpu.seal();
    wire::Enhancements options{};
    options.npcDensity = 4;
    constexpr uint32_t sp = stack + 4096, bp = sp + 2048, fleet = heap, a = heap + 0x1000, b = a + 0x4000,
                       c = b + 0x4000, me = c + 0x4000, loc = me + 0x3000, worldList = loc + 0x1000;
    constexpr uint32_t car = 0x656068, bike = 0x656228;
    using Vector = std::array<float, 3>;
    auto put = [&](uint32_t addr, auto value) { cpu.write(addr, &value, sizeof value); };
    auto read = [&](uint32_t addr) {
        uint32_t value;
        cpu.read(addr, &value, 4);
        return value;
    };
    auto scalar = [&](uint32_t addr) { return std::bit_cast<float>(read(addr)); };
    auto gate = [&](uint32_t site) {
        cpu.set(Reg::esp, sp);
        const auto exit = cpu.run(site, 10);
        expect(exit.why == Stop::import && exit.pc == external + 4 * gap, "traffic import");
        return world.dispatch(cpu, options);
    };
    auto position = [&](uint32_t id, Vector v) {
        put(id + 0x10, id + 0x1000);
        put(id + 0x1040, v);
    };
    auto vehicle = [&](uint32_t id, Vector p, Vector forward) {
        put(id, id == b ? bike : car);
        put(id + 0x2a8, 3);
        put(id + 0x250, id + 0x2000);
        put(id + 0x280, id + 0x800);
        put(id + 0x800 + 0x558, id);
        put(id + 0x800 + 0x584, 0);
        put(id + 0x800 + 0x450, 0);
        put(id + 0x800 + 0x53c, 0);
        put(id + 0x800 + 0x5e0, 0);
        put(id + 0x180, 0);
        put(id + 0x174, 0);
        put(id + 0x178, 0.f);
        put(id + 0x2040, Vector{});
        put(id + 0x1020, Vector{-forward[0], -forward[1], -forward[2]});
        position(id, p);
    };
    put(0x63e174, loc + 0x200);
    put(loc + 0x200, uint8_t(3));
    put(0x689ea8, me - 4);
    position(me, {5000, 0, 0});
    put(0x949a54, worldList);
    put(car + 0xa0, 0x112bc4);
    put(bike + 0xa0, 0x112bc4);
    put(0x68a788, fleet);
    put(0x68a78c, fleet + 8);
    put(fleet, a);
    put(fleet + 4, b);
    put(fleet + 8, c);
    vehicle(a, {0, 0, 0}, {0, 1, 0});
    vehicle(b, {0, 500, 0}, {0, 1, 0});
    cpu.set(Reg::ebp, bp);
    auto steer = [&](Vector target) {
        put(sp, a);
        put(sp + 4, 3);
        put(sp + 8, .75f);
        put(bp - 0x48, Vector{100, 200, 700});
        put(bp - 0x38, Vector{0, .8f, -.6f});
        put(a + 0x800 + 0x514, target);
        cpu.set(Reg::ecx, 0x108780);
        cpu.set(Reg::edi, a + 0x800);
        expect(gate(0x6eced) == 0x108780 && read(sp - 4) == 0x6ecef, "lost steering dispatch");
        return scalar(sp + 8);
    };
    expect(steer({100, 500, -200}) == 0 && steer({100, 200.1f, 900}) == 0,
           "slope or near point turned steering");
    expect(std::abs(steer({200, 300, 800}) - .5f) < .001f && read(sp + 4) == 1 &&
               std::abs(steer({0, 300, 400}) - .5f) < .001f && read(sp + 4) == 0 && steer({10, 100, 0}) == 1,
           "signed planar heading");
    put(me + 0x558, a);
    expect(steer({100, 500, 0}) == .75f && read(sp + 4) == 3, "player steering changed");
    put(me + 0x558, 0);
    put(a + 0x800 + 0x558, b);
    expect(steer({100, 500, 0}) == .75f && read(sp + 4) == 3, "unmatched driver changed");
    put(a + 0x800 + 0x558, a);
    auto centres = [&](int race) {
        put(0x689e98, worldList + 0x100);
        put(worldList + 0x108, worldList + 0x200);
        put(worldList + 0x214, race);
        cpu.set(Reg::esi, 0);
        expect(gate(0x1a239b) == 0x1a23a1, "traffic centres");
    };
    centres(0);
    auto ticks = [&](unsigned n) {
        for (unsigned i = 0; i < n; i++) {
            cpu.set(Reg::edi, 0);
            cpu.set(Reg::ecx, car);
            put(sp, a);
            put(sp + 4, i % 3 ? 17u : 16u);
            expect(gate(0x1a1eb2) == 0x112bc4 && read(sp - 4) == 0x1a1eb8, "lost vehicle update");
        }
    };
    ticks(260);
    expect(!read(a + 0x180), "reversing in normal queue");
    put(loc + 0x28, 3);
    auto clearance = [&](Vector p) {
        put(sp, loc);
        put(sp + 4, loc + 128);
        put(loc + 136, p);
        return gate(0x7fe99);
    };
    expect(clearance({0, 500, 0}) == 0x7fe9e && cpu.reg(Reg::eax) == 1 &&
               clearance({0, 500, 800}) == 0x7fbea && clearance({4000, 0, 0}) == 0x7fbea,
           "spawn clearance near slow vehicles or flyover");
    vehicle(b, {0, 500, 800}, {0, -1, 0});
    ticks(230);
    expect(!read(a + 0x180), "overpass mistaken for traffic");
    vehicle(b, {0, 500, 0}, {0, -1, 0});
    vehicle(c, {0, -400, 0}, {0, 1, 0});
    put(0x68a78c, fleet + 12);
    ticks(240);
    expect(!read(a + 0x180), "backed into occupied space");
    put(0x68a78c, fleet + 8);
    position(me, {0, 300, 0});
    ticks(240);
    expect(!read(a + 0x180), "maneuver next to player");
    position(me, {5000, 0, 0});
    centres(1);
    ticks(240);
    expect(!read(a + 0x180) && clearance({0, 0, 0}) == 0x7fbea, "race affected");
    centres(0);
    ticks(204);
    expect(!read(a + 0x180), "premature intervention");
    ticks(15);
    expect((read(a + 0x180) & 15) == 12 && scalar(a + 0x190) > 0 && scalar(a + 0x190) < .5f &&
               scalar(a + 0x178) == 0,
           "reverse should be short, straight and gentle");
    ticks(360);
    auto keep = [&]() {
        put(sp, loc);
        put(sp + 4, a);
        return gate(0x1a1baa);
    };
    position(me, {1200, 0, 0});
    expect(keep() == 0x1a8f6a, "recycled a car after the player returned");
    position(me, {5000, 0, 0});
    options.npcDensity = 2;
    expect(keep() == 0x1a1baf && cpu.reg(Reg::eax) == a, "did not defer stalled traffic for fade");
    options.npcDensity = 1;
    expect(keep() == 0x20ed0 && read(sp) == worldList && keep() == 0x1a8f6a, "stalled car recycle or reuse");
    vehicle(a, {0, 0, 0}, {0, 1, 0});
    vehicle(b, {0, -600, 0}, {0, 1, 0});
    put(b + 0x180, 0x20000000);
    put(b + 0x800 + 0x584, 4);
    ticks(2);
    expect(!read(a + 0x180), "yielded to stationary mission car");
    put(b + 0x2040, Vector{0, 6, 0});
    ticks(2);
    expect((read(a + 0x180) & 15) == 5 && scalar(a + 0x18c) > 0 && scalar(a + 0x18c) <= .5f &&
               scalar(a + 0x178) > 0 && scalar(a + 0x178) <= .3f && read(b + 0x180) == 0x20000000,
           "ambient car did not yield to mission traffic");
    vehicle(a, {0, 0, 0}, {0, 1, 0});
    put(me + 0x558, a);
    ticks(230);
    expect(!read(a + 0x180) && keep() == 0x1a8f6a, "traffic logic took over player");
    put(me + 0x558, 0);
    put(a + 0x180, 0x20000000);
    ticks(230);
    expect(read(a + 0x180) == 0x20000000 && keep() == 0x1a8f6a, "scripted car changed");
    vehicle(a, {0, 0, 0}, {0, 1, 0});
    vehicle(b, {0, 500, 0}, {0, -1, 0});
    ticks(217);
    position(a, {0, -450, 0});
    put(a + 0x180, 0);
    ticks(1);
    expect(!read(a + 0x180) && keep() == 0x1a8f6a, "recovery persisted after moving away");
    const auto result = world.frame(cpu, options);
    expect(result.steer == 5 && result.yields && result.reversals && result.recycled == 1 &&
               result.blocked == 1,
           "traffic diagnostics");

    // Run every driver at 2x density. Restore the native pedal requests before
    // each vehicle update so a previous override cannot satisfy a later check.
    options.npcDensity = 2;
    constexpr uint32_t d = worldList + 0x2000;
    constexpr Vector north{0, 1, 0}, east{1, 0, 0}, south{0, -1, 0};
    constexpr uint32_t drive = 0x10005, brake = 0x10006, reverse = 0x1000c;
    constexpr uint32_t allStopped = UINT32_MAX;
    unsigned fleetFrame = 0;
    auto fleetTicks = [&](std::initializer_list<uint32_t> order, unsigned count = 1, uint32_t waiting = 0,
                          unsigned elapsedMs = 0, uint32_t reversing = 0) {
        put(0x68a78c, fleet + 4 * uint32_t(order.size()));
        uint32_t slot = fleet;
        for (auto id : order) {
            put(slot, id);
            slot += 4;
        }
        for (unsigned i = 0; i < count; ++i) {
            for (auto id : order) {
                const bool stopped = waiting == allStopped || id == waiting;
                put(id + 0x180, stopped ? brake : id == reversing ? reverse : drive);
                put(id + 0x18c, .5f);
                put(id + 0x190, stopped ? 1.f : id == reversing ? .5f : 0.f);
                put(id + 0x178, .3f);
            }
            const unsigned ms = elapsedMs ? elapsedMs : (fleetFrame++ % 3 ? 17u : 16u);
            uint32_t index = 0;
            for (auto id : order) {
                cpu.set(Reg::edi, index++);
                cpu.set(Reg::ecx, read(id));
                put(sp, id);
                put(sp + 4, ms);
                expect(gate(0x1a1eb2) == read(read(id) + 0xa0), "fleet input dispatch");
            }
        }
    };
    // Pass the pedal through the vehicle update, then inject a fore/aft
    // impulse at the suspension site. Left/right travel and heave must stay.
    {
        constexpr uint32_t wheels = a + 0x3000;
        vehicle(a, {}, north);
        put(me + 0x558, a);
        put(a + 0x3c, north);
        put(a + 0x84, 4u);
        put(a + 0x88, wheels);
        auto springs = [&](float amplitude, bool check = false) {
            for (unsigned i = 0; i < 4; ++i) {
                const auto wheel = wheels + i * 0x48;
                const float lean = i < 2 ? amplitude : -amplitude;
                const float travel = (i % 2 ? 2.f : 4.f) + lean;
                const float rate = (i % 2 ? 3.f : 5.f) + 8 * lean;
                if (check)
                    expect(scalar(wheel + 0x3c) == travel && scalar(wheel + 0x40) == rate,
                           "incorrect suspension travel or rebound");
                else {
                    put(wheel + 0x34, uint8_t(1));
                    put(wheel + 0x3c, travel);
                    put(wheel + 0x40, rate);
                }
            }
        };
        auto brakingStep = [&](float speed, bool settle, bool ai = false, bool airborne = false) {
            put(a + 0x2040, Vector{0, speed, 0});
            fleetTicks({a}, 1, ai ? a : 0, 16);
            springs(1.5f);
            if (airborne)
                put(wheels + 0x34, uint8_t(0));
            cpu.set(Reg::edi, a);
            expect(gate(0xfd4cc) == 0xfd4cf && cpu.reg(Reg::eax) == a + 0x1000 && cpu.reg(Reg::esp) == sp,
                   "lost suspension dispatch");
            springs(settle ? 0.f : 1.5f, true);
            expect(scalar(a + 0x2044) == speed, "settling changed vehicle speed");
        };
        springs(0);
        put(a + 0x3dc, -1.f);
        brakingStep(4.9f, true);
        brakingStep(0.f, true);
        fleetTicks({a}, 15, 0, 16);
        brakingStep(5.f, false);
        brakingStep(2.f, false); // Still the same stop, now below the threshold.
        brakingStep(0.f, false);
        fleetTicks({a}, 15, 0, 16);
        put(a + 0x3dc, 0.f);
        put(me + 0x558, 0);
        springs(0);
        brakingStep(2.f, true, true);
        brakingStep(1.f, false); // Accelerating again.
        springs(0);
        brakingStep(-2.f, true); // Forward pedal while rolling backwards.
        brakingStep(-1.f, false, false, true);
        put(a + 0x84, 0u);
        put(a + 0x88, 0u);
    }
    centres(1);
    vehicle(a, {0, -800, 0}, north);
    vehicle(b, {-800, 0, 0}, east);
    put(a + 0x2040, Vector{0, 8, 0});
    put(b + 0x2040, Vector{8, 0, 0});
    fleetTicks({a, b});
    expect(read(a + 0x180) == drive && read(b + 0x180) == drive, "race crossing changed");
    centres(0);
    fleetTicks({a, b});
    expect(read(a + 0x180) == drive && read(b + 0x180) == brake && scalar(b + 0x190) > 0 &&
               scalar(b + 0x190) < .5f && scalar(b + 0x178) == .3f && scalar(b + 0x2040) == 8,
           "equal arrivals need one brake, preserving steering, flags and physics");
    fleetTicks({b, a});
    expect(read(a + 0x180) == drive && read(b + 0x180) == brake, "list order changed right of way");
    position(b, {-480, 0, 0});
    fleetTicks({a, b});
    expect(read(a + 0x180) == brake && read(b + 0x180) == drive, "ignored earlier arrival");
    position(b, {-800, 0, 0});
    put(a + 0x2040, Vector{});
    fleetTicks({a, b}, 1, a);
    expect(read(b + 0x180) == drive, "yielded to a stopped approach outside crossing");
    put(a + 0x2040, Vector{0, 8, 0});
    vehicle(c, {0, 500, 0}, north);
    fleetTicks({a, b, c});
    expect(read(a + 0x180) == brake && read(b + 0x180) == drive, "entered blocked exit");
    position(c, {0, 1000, 0});
    fleetTicks({a, b, c});
    expect(read(a + 0x180) == brake && read(b + 0x180) == drive, "left rear in crossing at queue gap");
    position(c, {0, 1300, 0});
    fleetTicks({a, b, c});
    expect(read(a + 0x180) == drive && read(b + 0x180) == brake, "did not release clear exit");
    position(a, {0, 80, 0});
    fleetTicks({a, b});
    expect(read(a + 0x180) == drive && read(b + 0x180) == drive, "braked for a car clearing before arrival");
    put(a + 0x2040, Vector{0, 1, 0});
    fleetTicks({a, b});
    expect(read(a + 0x180) == drive && read(b + 0x180) == brake, "cut off car inside crossing");
    position(a, {0, 480, 0});
    fleetTicks({a, b});
    expect(read(b + 0x180) == drive, "held cross traffic after exit");
    position(a, {0, -800, 800});
    fleetTicks({a, b});
    expect(read(a + 0x180) == drive && read(b + 0x180) == drive, "yielded to another road level");

    vehicle(a, {0, 0, 0}, north);
    vehicle(b, {0, 900, 0}, north);
    put(a + 0x2040, Vector{0, 8, 0});
    fleetTicks({a, b});
    expect(read(a + 0x180) == brake, "closed the gap behind a stopped car");
    put(b + 0x2040, Vector{0, 8, 0});
    fleetTicks({a, b});
    expect(read(a + 0x180) == drive, "braked behind flowing traffic");
    expect(clearance({0, -600, 0}) == 0x7fe9e && clearance({280, -600, 0}) == 0x7fbea &&
               clearance({0, -600, 800}) == 0x7fbea && clearance({0, -1050, 0}) == 0x7fbea,
           "2x spawn spacing around moving traffic");
    options.npcDensity = 1;
    centres(0);
    expect(clearance({0, -600, 0}) == 0x7fbea, "changed original spawn spacing");
    options.npcDensity = 2;
    centres(0);
    vehicle(b, {280, 600, 0}, north);
    fleetTicks({a, b});
    expect(read(a + 0x180) == drive, "braked for adjacent lane");

    // A stationary queue comes into view before the short crossing scan.
    // Ease off the accelerator first, then start braking progressively.
    vehicle(c, {0, 2200, 0}, north);
    fleetTicks({a, c}, 1, c);
    expect(read(a + 0x180) == drive && scalar(a + 0x18c) > 0 && scalar(a + 0x18c) < .5f,
           "did not ease off before reaching the queue");
    position(c, {0, 2000, 0});
    fleetTicks({c, a}, 1, c);
    expect(read(a + 0x180) == brake && scalar(a + 0x190) > 0 && scalar(a + 0x190) < .1f,
           "late or abrupt initial braking");
    fleetTicks({a, c}, 1, a);
    expect(read(a + 0x180) == brake && scalar(a + 0x190) == 1.f, "weakened native braking");
    fleetTicks({a, c}, 1, c, 16, a);
    expect(read(a + 0x180) == reverse && scalar(a + 0x190) == .5f, "changed native reverse");
    position(c, {0, 800, 0});
    fleetTicks({a, c}, 6, c, 16);
    expect(read(a + 0x180) == brake && scalar(a + 0x190) > .9f, "delayed emergency stop");
    position(c, {250, 2000, 0});
    fleetTicks({a, c});
    expect(read(a + 0x180) == drive && scalar(a + 0x18c) == .5f, "held back for distant adjacent lane");
    position(c, {0, 1200, 0});
    put(c + 0x2040, Vector{0, 7.9f, 0});
    fleetTicks({a, c});
    expect(read(a + 0x180) == drive && scalar(a + 0x18c) == 0, "brake pulse at near-matching speeds");

    // Start 12 m apart at 8 m/s. Let the leader slow to 3 m/s in two
    // seconds or stop completely. Feed both pedals back into the follower.
    auto followLeader = [&](unsigned fps, bool stop) {
        centres(1);
        centres(0);
        float speed = 8.f, lead = 8.f, separation = 12.f, previous = 0;
        for (unsigned frame = 0; frame < 6 * fps; ++frame) {
            const auto ms = (frame + 1) * 1000 / fps - frame * 1000 / fps;
            const float dt = float(ms) / 1000;
            position(c, {0, 100 * separation, 0});
            put(a + 0x2040, Vector{0, speed, 0});
            put(c + 0x2040, Vector{0, lead, 0});
            if (frame % 2)
                fleetTicks({a, c}, 1, 0, ms);
            else
                fleetTicks({c, a}, 1, 0, ms);
            const auto pedal = read(a + 0x180);
            const float pressure = pedal == brake ? scalar(a + 0x190) : 0.f;
            const float gas = pedal == drive ? scalar(a + 0x18c) : 0.f;
            expect(pedal == drive || pedal == brake, "reversed behind slowing traffic");
            if (stop)
                expect(pressure < .4f && separation > 5.5f, "braked late at a stopping queue");
            else {
                expect(pressure < .3f && std::abs(pressure - previous) < dt, "abrupt following brake");
                expect(speed - lead < 2.5f && separation > 8.f, "caught slowing leader too quickly");
            }
            speed = std::clamp(speed + dt * (8 * gas - 10 * pressure), 0.f, 8.f);
            lead = stop ? std::max(0.f, lead - 3.f * dt) : std::max(3.f, lead - 2.5f * dt);
            separation += (lead - speed) * dt;
            previous = pressure;
        }
        expect(std::abs(speed - lead) < .1f && (!stop || separation < 7.f), "did not settle behind leader");
        put(c + 0x2040, Vector{0, 8, 0});
        fleetTicks({a, c});
        expect(read(a + 0x180) == drive && scalar(a + 0x18c) > 0, "did not resume as the gap opened");
    };
    for (unsigned fps : {30u, 60u, 120u}) {
        followLeader(fps, false);
        followLeader(fps, true);
    }

    // Feed the decisions back into two short queues. A simple straight-line
    // model suffices to catch simultaneous entry and permanent mutual yields.
    struct Approach {
        uint32_t id;
        Vector heading;
        float along, speed = 8.f;
    };
    Approach cars[] = {{a, north, -1000}, {b, east, -1000}, {c, north, -1900}, {d, east, -1900}};
    for (auto& entry : cars)
        vehicle(entry.id, {}, entry.heading);
    for (unsigned frame = 0; frame < 600; ++frame) {
        for (const auto& [id, f, along, speed] : cars) {
            position(id, {along * f[0], along * f[1], 0});
            put(id + 0x2040, Vector{speed * f[0], speed * f[1], 0});
        }
        fleetTicks({d, a, c, b});
        for (auto& [id, f, along, speed] : cars) {
            const auto pedal = read(id + 0x180);
            expect(pedal == drive || pedal == brake, "unnecessary reverse at clear crossing");
            speed = std::clamp(speed + (pedal == brake ? -10.f * scalar(id + 0x190) : 4.f) / 60, 0.f, 8.f);
            along += speed * (100.f / 60);
        }
        for (auto& x : cars)
            for (auto& y : cars)
                expect(x.heading == y.heading || std::abs(x.along) > 330 || std::abs(y.along) > 330,
                       "conflicting approaches entered together");
    }
    for (auto& entry : cars)
        expect(entry.along > 400, "cross traffic did not resume");

    // A turning car is pinned against the side of a stationary car, with
    // two close followers. Open the gap from the tail, then free the leader.
    centres(1);
    centres(0);
    vehicle(a, {0, 0, 0}, north);
    vehicle(b, {0, 450, 0}, east);
    vehicle(c, {0, -460, 0}, north);
    vehicle(d, {0, -915, 0}, north);
    auto backing = [&](uint32_t id) { return (read(id + 0x180) & 15) == 12; };
    fleetTicks({a, b, c, d}, 110, b);
    expect(!backing(a) && !backing(c) && !backing(d), "premature queue relief");
    fleetTicks({a, b, c, d}, 20, b);
    expect(!backing(a) && !backing(c) && backing(d) && !scalar(d + 0x178),
           "boxed-in car did not request room from tail");
    position(me, {0, -1200, 0});
    fleetTicks({a, b, c, d}, 1, b);
    expect(!backing(d), "backed up towards player");
    position(me, {5000, 0, 0});
    position(d, {0, -1330, 0});
    put(d + 0x2040, Vector{0, 6, 0});
    fleetTicks({d, c, b, a}, 1, b);
    expect(!backing(c), "reversed into fast approaching follower");
    put(d + 0x2040, Vector{});
    fleetTicks({d, c, b, a}, 1, b);
    expect(!backing(a) && backing(c) && !backing(d), "space did not propagate up the queue");
    position(c, {0, -875, 0});
    position(d, {0, -1740, 0});
    fleetTicks({d, c, b, a}, 85, b);
    expect(backing(a) && read(b + 0x180) == brake && !backing(c) && !backing(d),
           "leader still boxed in after clearance");

    centres(1);
    centres(0);
    vehicle(a, {0, 0, 0}, north);
    vehicle(b, {0, 500, 0}, south);
    fleetTicks({b, a}, 220);
    expect(backing(a) && !backing(b), "both head-on drivers backed out");
    centres(1);
    centres(0);
    vehicle(c, {0, -460, 0}, north);
    fleetTicks({a, b, c}, 220);
    expect(!backing(a) && backing(b) && !backing(c), "did not prefer open rear");

    // An oblique standstill recorded at junction 738. Both native drivers
    // keep asking for the brake until the gap opens. Feed the requested
    // pedals back into a straight-line model, alternating the list order.
    auto cruise = [&](uint32_t id, Vector goal) {
        put(id + 0x800 + 0x584, 0x400);
        put(id + 0x800 + 0x450, 1);
        put(id + 0x800 + 0x53c, 250000);
        put(id + 0x800 + 0x514, goal);
    };
    for (unsigned fps : {30u, 60u, 120u}) {
        centres(1);
        centres(0);
        const Vector left{-.809f, .587f, 0}, down{-.098f, -.995f, 0};
        vehicle(a, {}, left);
        vehicle(c, {}, down);
        cruise(a, {-420, 468, 0});
        cruise(c, {-295, -157, 0});
        float x = 0, y = 0, vx = 0, vy = 0, retreat = 0;
        bool opened = false, held = false;
        for (unsigned frame = 0; frame < fps * 9; ++frame) {
            position(a, {left[0] * x, left[1] * x, 0});
            position(c, {-215 + down[0] * y, 527 + down[1] * y, 0});
            put(a + 0x2040, Vector{left[0] * vx, left[1] * vx, 0});
            put(c + 0x2040, Vector{down[0] * vy, down[1] * vy, 0});
            const auto ms = (frame + 1) * 1000 / fps - frame * 1000 / fps;
            const float dt = float(ms) / 1000;
            if (frame % 2)
                fleetTicks({a, c}, 1, opened ? 0 : allStopped, ms);
            else
                fleetTicks({c, a}, 1, opened ? 0 : allStopped, ms);
            expect(!backing(c), "the other driver also reversed");
            if (backing(a) && !retreat) {
                // Enter the translated pedal dispatcher and its real reverse
                // setter. A change at the old physics site left force at zero.
                put(car + 0x160, external + gap);
                put(a + 0x90, 4000.f);
                put(0x5f4040, 0x80000000u);
                cpu.set(Reg::esi, a);
                cpu.set(Reg::esp, sp);
                expect(cpu.run(0x113505, 16).pc == external + gap, "reverse missed the pedal dispatcher");
                put(cpu.reg(Reg::esp), returned);
                expect(cpu.run(0x108888, 12).why == Stop::returnedToHost && scalar(a + 0x1ac) < -1000.f,
                       "reverse did not generate wheel force");
            }
            if (opened && read(a + 0x180) == brake)
                held = true;
            vx = backing(a) ? -1.65f : read(a + 0x180) == brake ? 0.f : std::min(5.f, vx + 4.f * dt);
            vy = read(c + 0x180) == brake ? 0.f : std::min(5.f, vy + 4.f * dt);
            x += 100 * vx * dt;
            y += 100 * vy * dt;
            retreat = std::max(retreat, -x);
            opened = retreat > 165.f;
            expect(std::hypot(-215 + down[0] * y - left[0] * x, 527 + down[1] * y - left[1] * x) > 475,
                   "drivers closed the escape gap before the tail cleared");
        }
        std::printf("Junction 738 at %u FPS: reverse %.1f cm, exits %.1f %.1f cm\n", fps, retreat, x, y);
        expect(held && retreat < 260.f && x > 750 && y > 750, "oblique deadlock did not clear");
    }

    // Two drivers can hold the native brake at 7.4 m. Favour the side
    // that needs less room to clear, unless it has someone behind it.
    centres(1);
    centres(0);
    vehicle(a, {0, 0, 0}, {.616f, -.788f, 0});
    vehicle(c, {594, -447, 0}, {-.764f, .646f, 0});
    cruise(a, {731, -862, 0});
    cruise(c, {179, -98, 0});
    fleetTicks({c, a}, 100, allStopped);
    expect(!backing(a) && backing(c), "missed mutual stop at native braking distance");
    vehicle(d, {995, -788, 0}, {-.764f, .646f, 0});
    fleetTicks({a, c, d}, 1, allStopped);
    expect(!backing(c), "continued to reverse into new traffic");
    centres(1);
    centres(0);
    fleetTicks({c, a, d}, 100, allStopped);
    expect(backing(a) && !backing(c) && !backing(d), "preferred lateral clearance to a free rear");
    position(d, {-550, 705, 0});
    put(d + 0x1020, Vector{-.616f, .788f, 0});
    fleetTicks({d, a, c}, 1, a);
    expect(read(d + 0x180) == brake, "follower filled the gap during a reverse");
    centres(1);
    centres(0);
    vehicle(a, {0, 0, 0}, north);
    vehicle(c, {265, 470, 0}, south);
    cruise(a, {0, 2000, 0});
    cruise(c, {265, -2000, 0});
    fleetTicks({a, c}, 270, allStopped);
    expect(!backing(a) && !backing(c), "reversed for a separate opposing queue");

    // Both drivers can be inside the player's proximity radius while the
    // player is watching from the sidewalk, clear of both paths.
    position(c, {0, 520, 0});
    position(me, {360, 260, 0});
    fleetTicks({a, c}, 100, allStopped);
    expect(backing(a) && !backing(c), "a spectator beside the crossing prevented recovery");
    position(me, {0, -400, 0});
    fleetTicks({a, c}, 1, allStopped);
    expect(!backing(a) && !backing(c), "kept reversing when the player stepped behind the car");
    position(me, {5000, 0, 0});

    // A stopped leader was pushing against scenery on road 9030. Its
    // follower opened the gap from 7.84 to 8.21 m, leaving the rear scan
    // just before the leader could reverse. A normal stop needs no help.
    centres(1);
    centres(0);
    vehicle(a, {}, north);
    vehicle(c, {0, -784, 0}, north);
    cruise(a, {0, 2000, 0});
    cruise(c, {0, 2000, 0});
    fleetTicks({a, c}, 240, allStopped);
    expect(!backing(a) && !backing(c), "disturbed a normal stop");
    // Native drivers sometimes pulse reverse without getting free.
    for (unsigned i = 0; i < 15; ++i) {
        fleetTicks({a, c}, 9, c);
        put(a + 0x2040, Vector{0, -.55f, 0});
        fleetTicks({a, c}, 1, c, 0, a);
        put(a + 0x2040, Vector{});
    }
    fleetTicks({a, c}, 1, c);
    expect(!backing(a) && backing(c), "did not make room behind a wedged leader");
    position(c, {0, -821, 0});
    fleetTicks({c, a}, 70);
    expect(backing(a) && read(c + 0x180) == brake, "lost recovery when the follower opened the gap");

    centres(1);
    centres(0);
    vehicle(a, {0, 0, 0}, north);
    vehicle(c, {0, 1080, 0}, south);
    put(a + 0x2040, Vector{0, 8, 0});
    put(c + 0x2040, Vector{0, -8, 0});
    fleetTicks({a, c});
    expect(read(a + 0x180) == brake && read(c + 0x180) == brake, "ignored opposing approach");
    position(c, {300, 1080, 0});
    fleetTicks({a, c});
    expect(read(a + 0x180) == drive && read(c + 0x180) == drive, "braked in separate opposing lanes");
    vehicle(c, {-310, 240, 0}, east);
    put(c + 0x2040, Vector{6, 0, 0});
    fleetTicks({a, c});
    expect(read(a + 0x180) == drive && read(c + 0x180) == brake, "both noses entered a late crossing");
    vehicle(c, {0, 720, 0}, north);
    put(a + 0x2040, Vector{});
    put(c + 0x24, uint8_t(Traffic::limoType));
    fleetTicks({a, c}, 240, c);
    expect(read(a + 0x180) == brake && !backing(c), "overlapped a long car in a stationary queue");
    put(c + 0x24, uint8_t(0));

    // Free-driving vehicles use the moving arrival branch. Keep path lists,
    // mission drivers, racing, a blocked approach and the original stack intact.
    centres(1);
    centres(0);
    constexpr auto driver = a + 0x800;
    vehicle(a, {0, -480, 0}, north);
    put(driver + 0x584, 0x800400);
    put(driver + 0x450, 1);
    put(driver + 0x53c, 250000);
    put(driver + 0x514, Vector{0, 0, 0});
    put(a + 0x2040, Vector{0, 8, 0});
    auto arrival = [&] {
        put(sp, driver);
        return gate(0xc9cd2);
    };
    fleetTicks({a});
    expect(arrival() == 0xc9cd9 && cpu.reg(Reg::esp) == sp && read(a + 0x180) == drive,
           "unobstructed vehicle stopped at its waypoint");
    put(driver + 0x514, Vector{0, 460, 0});
    expect(arrival() == 0xc9cd7 && cpu.reg(Reg::esp) == sp, "premature arrival");
    put(0x688d1c, 1);
    expect(arrival() == 0x6ed2c, "ignored native hold on arrival");
    put(0x688d1c, 0);
    put(driver + 0x5e0, loc);
    expect(arrival() == 0x6ed2c && cpu.reg(Reg::esp) == sp - 4, "skipped stop on explicit path");
    put(driver + 0x5e0, 0);
    put(driver + 0x584, 0x404);
    expect(arrival() == 0x6ed2c, "changed mission stop");
    put(driver + 0x584, 0x400);
    vehicle(b, {0, 60, 0}, north);
    fleetTicks({a, b}, 1, b);
    expect(arrival() == 0x6ed2c, "ignored stopped vehicle on approach");
    centres(1);
    expect(arrival() == 0x6ed2c, "race stop bypassed");
    centres(0);

    // Two triangles. The right exit is reachable from the outside lane.
    // From the inside lane continue through both triangles to the north.
    constexpr auto graph = d + 0x4000, nav = graph + 0x200, edges = graph + 0x300;
    put(a + 0x18, graph);
    put(graph + 0x30, nav);
    put(nav + 0x54, uint16_t(6));
    put(nav + 0x56, uint16_t(2));
    put(bp + 4, 0x65cd1);
    put(bp + 12, graph);
    put(bp + 16, 0);
    put(bp + 20, 1);
    put(bp - 0x4c, 39);
    put(0x6886bc, graph + 0x400);
    put(0x6886d0, graph + 0x500);
    put(0x6856cc, graph + 0x600);
    put(0x6856c8, graph + 0x700);
    put(graph + 0x418, edges);
    put(graph + 0x518, graph + 0x800);
    put(graph + 0x618, graph + 0x900);
    put(graph + 0x800, std::array<uint8_t, 2>{65, 129});
    put(graph + 0x900, std::array<uint16_t, 6>{0, 1, 2, 0, 2, 3});
    put(graph + 0x700, std::array<int16_t, 12>{-75, 0, 0, 75, 0, 0, 75, 150, 0, -75, 150, 0});
    for (unsigned i = 0; i < 3; ++i)
        put(edges + 4 * i, edges + 16 + 4 * i);
    put(edges + 16, std::array<uint16_t, 6>{0x600d, 0xc000, 0x600e, 0x600f, 0xc001, 0xffff});
    auto selectEdge = [&](unsigned seed) {
        cpu.set(Reg::ebp, bp);
        cpu.set(Reg::ecx, seed);
        expect(gate(0x58774) == 0x58777 && cpu.reg(Reg::esp) == sp && read(bp - 0x28) == cpu.reg(Reg::ecx),
               "navigation scan lost its start edge");
        return cpu.reg(Reg::ecx);
    };
    put(driver + 0x514, Vector{0, 0, 0});
    fleetTicks({a});
    expect(selectEdge(1) == 2, "inside lane cut across outside lane");
    put(nav + 0x52, uint16_t(3));
    put(nav + 0x56, uint16_t(1));
    put(bp - 0x4c, 0);
    expect(selectEdge(2) == 1 && read(nav + 0x54) == 0x20006, "lost exit lane in junction");
    put(bp + 4, 0);
    expect(selectEdge(2) == 2, "changed an unrelated route");
    put(bp + 4, 0x65cd1);
    put(nav + 0x52, uint16_t(0));
    put(nav + 0x56, uint16_t(1));
    put(bp - 0x4c, 39);
    expect(selectEdge(1) == 1, "suppressed legal right turn with clear exit");
    vehicle(b, {500, 300, 0}, east);
    fleetTicks({a, b}, 1, b);
    expect(selectEdge(1) == 2, "selected congested right exit over open road");

    // At junction 249 the exit normal points 22.6 degrees east of a road
    // running due north. Follow both the short connector and the long road
    // with a rear-axle model and a small delay in the body's yaw response.
    for (unsigned fps : {30u, 60u, 120u}) {
        centres(1);
        centres(0);
        put(graph + 0x700, std::array<int16_t, 9>{1037, 3378, 0, 912, 3430, 0, 1037, 3253, 0});
        put(graph + 0x800, uint8_t(64));
        put(edges + 16, uint16_t(0x600e));
        put(edges + 20, uint16_t(0xffff));
        put(edges + 24, uint16_t(0x600d));
        put(nav + 0x54, uint16_t(6));
        float x = 4321.4f, y = 13174.75f, yaw = std::atan2(-.99858f, .05326f);
        float speed = 8.f, rate = 0, overshoot = 0, countersteer = 0;
        vehicle(a, {x, y, 0}, {std::sin(yaw), std::cos(yaw), 0});
        put(driver + 0x584, 0x400);
        put(driver + 0x450, 1);
        put(driver + 0x53c, 250000);
        put(driver + 0x514, Vector{4148, 13262, 0});
        fleetTicks({a});
        expect(selectEdge(0) == 0, "lost right turn onto northbound road");
        constexpr Vector targets[] = {{3898, 13616, 0}, {3898, 13958, 0}, {3898, 26664, 0}};
        unsigned target = 0;
        for (unsigned i = 0; i < 5 * fps; ++i) {
            const auto ms = (i + 1) * 1000 / fps - i * 1000 / fps;
            const float dt = .001f * ms, fx = std::sin(yaw), fy = std::cos(yaw);
            if (target < 2 && std::hypot(x - targets[target][0], y - targets[target][1]) < 500.f) {
                ++target;
                put(nav + 0x54, uint16_t(3));
            }
            put(driver + 0x514, targets[target]);
            position(a, {x, y, 0});
            put(a + 0x1020, Vector{-fx, -fy, 0});
            put(a + 0x2040, Vector{speed * fx, speed * fy, 0});
            put(a + 0x2048, -rate);
            fleetTicks({a}, 1, 0, ms);
            const float wheel = scalar(a + 0x178) * (read(a + 0x174) ? 1.f : -1.f);
            const float gas = read(a + 0x180) == drive ? scalar(a + 0x18c) : 0.f;
            const float pressure = read(a + 0x180) == brake ? scalar(a + 0x190) : 0.f;
            rate += (wheel * speed / 4.6f - rate) * (1 - std::exp(-dt / .065f));
            x += dt * (fx * 100 * speed + fy * rate * 130);
            y += dt * (fy * 100 * speed - fx * rate * 130);
            yaw += dt * rate;
            speed = std::clamp(speed + dt * (8 * gas - 14 * pressure), 0.f, 8.f);
            overshoot = std::max(overshoot, yaw);
            countersteer = std::max(countersteer, -wheel);
        }
        expect(overshoot < .09f && countersteer < .15f, "oversteered and snapped back after a right turn");
        expect(target == 2 && y > 15000 && std::abs(x - 3898) < 25.f, "missed the exit lane");
    }

    // A skew entrance from the city graph (face 492), plus its mirror.
    // Follow the turn with a rear-axle bicycle model. Check the swept
    // rectangle, not just whether the front axle passes the post.
    for (int sign : {1, -1}) {
        centres(1);
        centres(0);
        const float side = float(sign);
        put(graph + 0x700, std::array<int16_t, 9>{int16_t(-3211 * sign), 977, 205, int16_t(-3564 * sign),
                                                  1118, 199, int16_t(-3237 * sign), 848, 205});
        put(graph + 0x800, uint8_t(195));
        put(edges + 16, uint16_t(0x600e));
        put(edges + 20, uint16_t(0xffff));
        put(edges + 24, uint16_t(0x600d));
        put(nav + 0x52, uint16_t(0));
        put(nav + 0x54, uint16_t(6));
        put(nav + 0x56, uint16_t(1));
        float x = -12698.8f * side, y = 3633.f, yaw = std::atan2(-.870f * side, .494f);
        vehicle(a, {x, y, 205}, {std::sin(yaw), std::cos(yaw), 0});
        put(driver + 0x584, 0x400);
        put(driver + 0x450, 1);
        put(driver + 0x53c, 250000);
        put(driver + 0x514, Vector{-12896.f * side, 3650, 205});
        fleetTicks({a});
        expect(selectEdge(0) == 0, "lost skew turn");
        put(driver + 0x514, Vector{-13079.3f * side, 4002, 205});
        if (sign == 1) {
            position(me, {x + 160, y + 300, 205});
            put(a + 0x174, 1);
            fleetTicks({a});
            expect(!read(a + 0x174) && read(a + 0x180) == drive,
                   "spectator disabled clearance or changed the pedals");
            position(me, {5000, 0, 0});
        }
        float closest = 1000.f;
        for (int i = 0; i < 190; ++i) {
            const float fx = std::sin(yaw), fy = std::cos(yaw);
            const float dx = -12844.f * side - x, dy = 3908.f - y;
            closest = std::min(closest, std::hypot(std::max(0.f, std::abs(dx * fx + dy * fy) - 220),
                                                   std::max(0.f, std::abs(dx * fy - dy * fx) - 105)));
            if (i == 12) {
                put(nav + 0x54, uint16_t(3));
                put(driver + 0x514, Vector{-11966.f * side, 6789, 205});
            }
            position(a, {x, y, 205});
            put(a + 0x1020, Vector{-fx, -fy, 0});
            put(a + 0x2040, Vector{5 * fx, 5 * fy, 0});
            fleetTicks({a});
            const float wheel = scalar(a + 0x178) * (read(a + 0x174) ? 1.f : -1.f);
            const float rotation = wheel * (500.f / 60) / 460.f;
            put(a + 0x2048, rotation * 60);
            x += fx * (500.f / 60) + fy * rotation * 145.f;
            y += fy * (500.f / 60) - fx * rotation * 145.f;
            yaw += rotation;
        }
        std::printf("Turn %d post clearance %.1f cm, exit %.1f %.1f\n", sign, closest, x, y);
        expect(closest >= 45.f && y > 4500.f, "cut through a signal post or failed to leave the junction");
        // Repeat from rest, simulating a stall with no vehicle ahead.
        // A stationary steering limiter must not disable queue recovery.
        centres(1);
        centres(0);
        put(nav + 0x54, uint16_t(6));
        position(a, {-12698.8f * side, 3633, 205});
        put(a + 0x1020, Vector{.870f * side, -.494f, 0});
        put(a + 0x2040, Vector{});
        put(driver + 0x514, Vector{-12896.f * side, 3650, 205});
        fleetTicks({a});
        expect(selectEdge(0) == 0, "lost turn at a standstill");
        put(driver + 0x514, Vector{-13079.3f * side, 4002, 205});
        fleetTicks({a}, 215);
        expect(backing(a) && !scalar(a + 0x178), "no straight escape from a signal pole");
        fleetTicks({a}, 65);
        expect(!backing(a) && scalar(a + 0x178) > .25f && read(a + 0x174) == (sign < 0),
               "repeated the blocked steering angle after reversing");
    }
    put(a + 0x1020, south);
    put(a + 0x2040, Vector{0, 8, 0});
    put(driver + 0x514, Vector{0, 0, 0});

    // Turn onto a 127 m straight. Correct a 1.5 m drift using a nearby
    // position on the exit lane. A distant target alone barely turns at all.
    centres(1);
    centres(0);
    position(a, {0, -480, 0});
    fleetTicks({a});
    position(a, {150, 100, 0});
    put(driver + 0x514, Vector{0, 12700, 0});
    fleetTicks({a});
    expect(scalar(a + 0x178) > 0 && scalar(a + 0x178) < .1f && !read(a + 0x174),
           "instant full lock or wrong direction at lane change");
    fleetTicks({a}, 8);
    expect(scalar(a + 0x178) > .2f && scalar(a + 0x178) < .6f, "did not track exit lane");
    position(a, {0, 600, 0});
    fleetTicks({a}, 10);
    expect(read(a + 0x180) == drive && !scalar(a + 0x178), "did not unwind steering or resume");
    put(a + 0x180, 0x1000c);
    put(a + 0x178, 1.f);
    ticks(1);
    expect(read(a + 0x180) == 0x10004 && !scalar(a + 0x178), "reversed at cruising speed");
    put(a + 0x2040, Vector{});
    put(a + 0x180, 0x1000c);
    ticks(1);
    expect(read(a + 0x180) == 0x1000c, "suppressed a genuine low-speed reverse");

    auto parked = [&](uint32_t id, float side, float along) {
        vehicle(id, {side, along, 0}, north);
        put(id + 0x280, 0);
        put(id + 0x2a8, 17);
    };
    auto approachParking = [&] {
        centres(1);
        centres(0);
        vehicle(a, {0, 0, 0}, north);
        put(a + 0x18, graph);
        put(nav + 0x54, uint16_t(3));
        put(driver + 0x584, 0x400);
        put(driver + 0x450, 1);
        put(driver + 0x53c, 250000);
        put(driver + 0x514, Vector{0, 8500, 0});
        parked(c, 110, 1300);
        position(me, {5000, 0, 0});
    };
    approachParking();
    vehicle(d, {-320, 3550, 0}, south);
    put(d + 0x2040, Vector{0, -11, 0});
    fleetTicks({a, c, d}, 240);
    expect(read(a + 0x180) == brake && !backing(a), "pulled out into approaching traffic");
    position(d, {-320, 3550, 500});
    fleetTicks({a, c, d}, 6, a);
    expect(read(a + 0x180) == drive && !read(a + 0x174) && scalar(a + 0x178) > .2f,
           "did not start passing once adjacent lane cleared");
    position(d, {-250, 700, 0});
    fleetTicks({a, c, d});
    expect(read(a + 0x180) == brake, "did not yield to an intruder during a pass");
    approachParking();
    vehicle(d, {-310, -950, 0}, north);
    put(d + 0x2040, Vector{0, 12, 0});
    fleetTicks({d, c, a});
    expect(read(a + 0x180) == brake, "cut off a faster car from behind");
    position(d, {0, 2120, 0});
    put(d + 0x2040, Vector{});
    fleetTicks({a, c, d});
    expect(read(a + 0x180) == brake, "entered a blocked return gap");
    position(d, {0, -580, 0});
    fleetTicks({a, c, d}, 8, a);
    expect(read(a + 0x180) == drive && !backing(d), "stationary follower blocked queue leader");
    approachParking();
    put(c + 0x2a8, 3);
    put(c + 0x280, c + 0x800);
    fleetTicks({a, c}, 10, c);
    expect(!scalar(a + 0x178), "passed a waiting driver as a parked car");
    approachParking();
    put(nav + 0x54, uint16_t(6));
    fleetTicks({a, c}, 10);
    expect(!scalar(a + 0x178), "started a pass inside a junction");
    put(nav + 0x54, uint16_t(3));
    position(me, {-350, 1000, 0});
    fleetTicks({a, c});
    expect(read(a + 0x180) == brake, "drove through player in adjacent lane");

    // The outer lane has enough width to move just one metre. Start before
    // the old 15 m cutoff, even with a car using the next lane.
    approachParking();
    parked(c, 180, 2050);
    put(a + 0x2040, Vector{0, 8, 0});
    vehicle(d, {-360, 900, 0}, south);
    put(d + 0x2040, Vector{0, -8, 0});
    fleetTicks({d, c, a}, 8);
    expect(!read(a + 0x174) && scalar(a + 0x178) > .25f && scalar(a + 0x178) < .45f,
           "did not use the clear part of the outer lane early");
    position(d, {-300, 900, 0});
    fleetTicks({a, d, c});
    expect(read(a + 0x180) == brake, "narrow pass ignored an oncoming car");

    // Followers can take the same path with a safe headway, but must
    // still brake for the leader if it stops alongside the parked car.
    approachParking();
    parked(c, 180, 1940);
    vehicle(d, {0, 1050, 0}, north);
    put(d + 0x18, graph);
    put(d + 0x800 + 0x584, 0x400);
    put(d + 0x800 + 0x450, 1);
    put(d + 0x800 + 0x53c, 250000);
    put(d + 0x800 + 0x514, Vector{0, 8500, 0});
    put(a + 0x2040, Vector{0, 5, 0});
    put(d + 0x2040, Vector{0, 5, 0});
    fleetTicks({a, c, d}, 8, a);
    expect(read(a + 0x180) == drive && read(d + 0x180) == drive && !read(a + 0x174) &&
               scalar(a + 0x178) > .25f,
           "moving leader monopolized the passing lane");
    put(d + 0x2040, Vector{});
    fleetTicks({d, a, c});
    expect(read(a + 0x180) == brake, "did not stop behind a stalled passing car");
    approachParking();
    parked(c, 165, 1550);
    fleetTicks({a, c}, 4, a);
    parked(d, 105, 900);
    fleetTicks({d, a, c}, 6, a);
    expect(read(a + 0x180) == drive && !read(a + 0x174) && scalar(a + 0x178) > .4f,
           "nearer space filling last blocked an active pass");

    // A road marker on the edge of the outside lane. The parked car is
    // almost dead ahead, slightly to the left, with no room at the kerb.
    approachParking();
    put(graph + 0x60c, graph + 0xa00);
    put(nav + 0x52, uint16_t(0));
    put(graph + 0xa00, std::array<uint16_t, 3>{0, 1, 2});
    put(graph + 0x700, std::array<int16_t, 9>{-190, 2125, 0, 60, 2125, 0, 60, -200, 0});
    parked(c, -15, 1400);
    position(me, {390, 300, 0});
    fleetTicks({a, c}, 8, a);
    expect(read(a + 0x180) == drive && !read(a + 0x174) && scalar(a + 0x178) > .2f,
           "chose pavement or stopped for a spectator outside the borrowed lane");
    position(me, {-260, 220, 0});
    fleetTicks({a, c});
    expect(read(a + 0x180) == brake, "failed to stop for player entering the pass");
    // The neighbouring direction has a separate road triangle. Only
    // borrow it when it is connected and clear, even with a closer SUV
    // entirely off the lane.
    approachParking();
    parked(c, 20, 1350);
    parked(d, 285, 650);
    put(graph + 0x700, std::array<int16_t, 12>{-62, 2125, 0, 62, 2125, 0, -62, -3250, 0, -200, -3250, 0});
    put(graph + 0xa00, std::array<uint16_t, 6>{0, 1, 2, 2, 0, 3});
    put(graph + 0x40c, graph + 0xb00);
    put(graph + 0xb08, graph + 0xb30);
    put(graph + 0xb30, uint16_t(0xc001));
    fleetTicks({a, c, d}, 3, a);
    expect(read(a + 0x180) == brake, "borrowed a junction as an adjacent road lane");
    put(graph + 0xb30, uint16_t(0x6001));
    fleetTicks({d, c, a}, 6, a);
    expect(read(a + 0x180) == drive && !read(a + 0x174) && scalar(a + 0x178) > .2f,
           "missed connected road beside a parked car");
    put(graph + 0x40c, 0);
    // The last bay can end just before a marker. Keep the manoeuvre
    // entirely on this road, and hand control back at the junction.
    approachParking();
    parked(c, 140, 1350);
    put(driver + 0x514, Vector{0, 1500, 0});
    put(graph + 0x700, std::array<int16_t, 9>{-190, 375, 0, 60, 375, 0, 60, -200, 0});
    fleetTicks({a, c}, 8, a);
    expect(read(a + 0x180) == drive && !read(a + 0x174), "missed the last space on a wide road");
    put(nav + 0x54, uint16_t(6));
    fleetTicks({a, c}, 1, a);
    expect(read(a + 0x180) == brake, "continued a parking pass into a junction");
    put(graph + 0x700, std::array<int16_t, 9>{-190, 2125, 0, 60, 2125, 0, 60, -200, 0});
    approachParking();
    parked(c, 40, 470);
    position(me, {0, -320, 0});
    fleetTicks({a, c}, 4);
    expect(read(a + 0x180) == brake, "reversed onto player to make room");
    approachParking();
    parked(c, 40, 470);
    vehicle(d, {0, -510, 0}, north);
    vehicle(b, {0, -980, 0}, north);
    fleetTicks({b, c, d, a}, 3);
    expect(backing(b) && !backing(d) && read(a + 0x180) == brake,
           "tight parking queue did not open from the tail");
    position(b, {0, -1310, 0});
    fleetTicks({a, b, c, d});
    expect(backing(d) && !backing(a), "did not pass the gap to the next follower");
    position(b, {0, -1710, 0});
    position(d, {0, -860, 0});
    fleetTicks({b, c, d, a});
    expect(backing(a) && read(d + 0x180) == brake, "released follower into leader's run-up");
    // Model the lead and the immediate follower until the lead is back
    // in its lane. Model a native stop until the car is past the obstacle.
    float leaderX = 0, leaderY = 0, heading = 0, followerY = -860, speed = 0;
    bool pulledOut = false;
    for (unsigned i = 0; i < 900; ++i) {
        const float dx = std::sin(heading), dy = std::cos(heading);
        position(a, {leaderX, leaderY, 0});
        put(a + 0x1020, Vector{-dx, -dy, 0});
        put(a + 0x2040, Vector{speed * dx, speed * dy, 0});
        position(d, {0, followerY, 0});
        fleetTicks({d, c, a}, 1, leaderY < 1000 ? a : 0);
        if (backing(d))
            followerY -= 160.f / 60;
        if (backing(a)) {
            expect(!pulledOut && !scalar(a + 0x178), "reversed again after pulling out");
            speed = -1.45f;
        } else if (read(a + 0x180) == drive) {
            pulledOut = true;
            speed = 5.f;
        } else
            speed = 0;
        expect(leaderY - followerY > 590, "reversed too close to follower");
        const float wheel = scalar(a + 0x178) * (read(a + 0x174) ? 1.f : -1.f);
        heading += wheel * speed / (60 * 5.5f);
        leaderX += dx * speed * (100.f / 60);
        leaderY += dy * speed * (100.f / 60);
        if (leaderY > 20 && leaderY < 920)
            expect(leaderX < -170, "clipped car during close-range pass");
        if (pulledOut && leaderY > 2350)
            break;
    }
    expect(pulledOut && leaderY > 2350 && std::abs(leaderX) < 45,
           "bumper-to-bumper leader did not return to the road");
    put(d + 0x18, graph);
    put(d + 0x800 + 0x584, 0x400);
    put(d + 0x800 + 0x450, 1);
    put(d + 0x800 + 0x53c, 250000);
    put(d + 0x800 + 0x514, Vector{0, 8500, 0});
    position(d, {0, -920, 0});
    fleetTicks({a, c, d}, 6, d);
    expect(read(d + 0x180) == drive && !read(d + 0x174) && scalar(d + 0x178) > .2f,
           "follower did not inherit the clear passing lane");
    put(graph + 0x60c, 0);

    // Feed steering back into a simple bicycle model. Check both kerbs,
    // body clearance, no reversal and a return to the original centreline.
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        approachParking();
        const float side = scenario == 0 ? -1.f : 1.f;
        parked(c, side * 110.f, 1450);
        // A 13.95 m gap occurs between actual parallel spaces. Populate
        // the second space after the first steering command in this case.
        const float last = scenario == 0 ? 1450.f : scenario == 1 ? 2180.f : 2845.f;
        if (scenario)
            parked(d, scenario == 1 ? 110.f : 85.f, last);
        float x = 0, y = 0, yaw = 0;
        for (unsigned i = 0; i < 660; ++i) {
            const float dx = std::sin(yaw), dy = std::cos(yaw);
            position(a, {x, y, 0});
            put(a + 0x1020, Vector{-dx, -dy, 0});
            put(a + 0x2040, Vector{5 * dx, 5 * dy, 0});
            if (scenario == 1 || (scenario == 2 && i >= 80))
                fleetTicks({a, d, c});
            else
                fleetTicks({a, c});
            expect(!backing(a) && read(c + 0x180) == drive && !read(c + 0x280),
                   "reversed or took control of parked car");
            const float wheel = scalar(a + 0x178) * (read(a + 0x174) ? 1.f : -1.f);
            yaw += wheel * 5.f / (60 * 5.5f);
            x += dx * (500.f / 60);
            y += dy * (500.f / 60);
            if (y > 1000.f && y < last + 450.f)
                expect(-side * x > 95.f && read(a + 0x180) == drive, "cut in or stopped between parked cars");
        }
        expect(y > 4000 && std::abs(x) < 40 && std::abs(yaw) < .08f, "did not rejoin lane after pass");
    }

    // Pass a reusable parking marker and a distinct stack position through
    // the real first setter. Both halves of the road share a diagonal.
    approachParking();
    constexpr auto marker = graph + 0xc00, local = bp - 0x70;
    put(graph + 0x60c, graph + 0xa00);
    put(graph + 0x40c, graph + 0xb00);
    put(graph + 0x700, std::array<int16_t, 12>{-190, 2125, 0, 60, 2125, 0, 60, -200, 0, -190, -200, 0});
    put(graph + 0xa00, std::array<uint16_t, 6>{0, 1, 2, 2, 3, 0});
    put(graph + 0xb04, graph + 0xb20);
    put(graph + 0xb08, graph + 0xb30);
    put(graph + 0xb20, std::array<uint16_t, 2>{0x2001, 0x2000});
    put(graph + 0xb30, std::array<uint16_t, 2>{0x6001, 0x6000});
    put(marker, 3u);
    put(marker + 0x14, std::array<float, 4>{0, 0, 1, 0});
    put(loc + 0x28, 17);
    put(bp + 8, loc);
    put(bp + 12, marker);
    put(car + 0x6c, 0x123456u);
    auto place = [&](float x) {
        put(marker + 8, Vector{x, 0, 196});
        put(local, Vector{x, 0, -4});
        put(sp, c);
        put(sp + 4, local);
        cpu.set(Reg::ebp, bp);
        cpu.set(Reg::eax, car);
        expect(gate(0x8298f) == 0x123456 && cpu.reg(Reg::esp) == sp - 4 && read(sp - 4) == 0x82992 &&
                   read(sp + 4) == local && scalar(local + 4) == 0 && scalar(local + 8) == -4 &&
                   scalar(marker + 8) == x && scalar(c + 0x1040) == 110,
               "changed marker, existing vehicle, height or position setter dispatch");
        return scalar(local);
    };
    expect(place(110) == 140 && place(110) == 140 && place(165) == 175 && place(190) == 190,
           "parking shift accumulated or crossed the verge");
    put(marker + 2, uint16_t(3));
    expect(place(-630) == -660 && place(110) == 140, "missed the opposite verge or adjacent road triangle");
    put(marker, 3u);
    put(graph + 0xb20, uint16_t(0xc001));
    expect(place(110) == 110, "treated a junction as a verge");
    put(graph + 0xb20, uint16_t(0x2001));
    put(marker, 0u);
    expect(place(110) == 110, "shifted a parking lot space");
    put(marker, 3u);
    put(marker + 0x14, std::array<float, 4>{0, 0, .70710678f, .70710678f});
    expect(place(110) == 110, "shifted a perpendicular parking space");
    put(marker + 0x14, std::array<float, 4>{0, 0, 1, 0});
    put(c + 0x180, 0x20000000);
    expect(place(110) == 110, "shifted scripted vehicle");
    put(c + 0x180, 0);
    put(c + 0x280, driver);
    expect(place(110) == 110, "shifted occupied vehicle");
    put(c + 0x280, 0);
    put(me + 0x558, c);
    expect(place(110) == 110, "shifted player's vehicle");
    put(me + 0x558, 0);
    centres(1);
    expect(place(110) == 110, "shifted parking during a race");
    centres(0);
    vehicle(d, {320, 80, 0}, north);
    fleetTicks({d});
    expect(place(110) == 110, "shifted into an occupied space");

    // The two ends border junctions. The south edge can only be found
    // through the other triangle, even for a marker very close to it.
    put(graph + 0xb00, graph + 0xb10);
    put(graph + 0xb10, std::array<uint16_t, 2>{0xc001, 0xc002});
    auto parkingSite = [&](float y, float z = 196.f, float x = 110.f) {
        put(marker + 8, Vector{x, y, z});
        put(sp, loc);
        put(sp + 4, marker);
        const auto target = gate(0x7fe99);
        if (target == 0x7fbea)
            return true;
        expect(target == 0x7fe9e && cpu.reg(Reg::eax) == 1 && cpu.reg(Reg::esp) == sp,
               "did not advance past an unsafe parking marker");
        return false;
    };
    auto parkingModel = [&](unsigned model) {
        cpu.set(Reg::ebp, bp);
        cpu.set(Reg::esi, model);
        const auto target = gate(0x827a9);
        expect((target == 0x827ac || target == 0x8289f) && cpu.reg(Reg::esp) == sp &&
                   cpu.reg(Reg::eax) == loc && cpu.reg(Reg::esi) == model && read(bp + 12) == marker,
               "lost parking model selection state");
        return target == 0x827ac;
    };
    // A storefront marker on the back half of a sidewalk, separated
    // from the street by a second connected pavement triangle.
    centres(1);
    centres(0);
    put(marker, 0u);
    put(graph + 0x600, graph + 0xa00);
    put(graph + 0x604, graph + 0xa00);
    put(graph + 0x400, graph + 0xb00);
    put(graph + 0x404, graph + 0xb00);
    put(graph + 0xb10, std::array<uint16_t, 2>{0xffff, 0xffff});
    put(graph + 0xb20, std::array<uint16_t, 2>{0x6001, 0xffff});
    put(graph + 0xb30, std::array<uint16_t, 2>{0x2001, 0x2000});
    put(graph + 0x700, std::array<int16_t, 12>{-125, 175, 185, 60, 175, 185, 60, -175, 185, -125, -175, 185});
    put(marker + 2, uint16_t(3));
    expect(parkingSite(0, 196, -250) && place(-250) == 30 && place(-250) == 30,
           "storefront car did not move out toward the curb");
    expect(place(-150) == 110, "lost curb clearance");
    put(marker + 2, uint16_t(0));
    expect(place(135) == 135, "shifted a close car");
    put(marker + 2, uint16_t(3));
    put(marker + 0x14, std::array<float, 4>{0, 0, .70710678f, .70710678f});
    expect(place(-250) == -250, "shifted an angled storefront car");
    put(marker + 0x14, std::array<float, 4>{0, 0, 1, 0});
    put(graph + 0xb32, uint16_t(0xffff));
    expect(place(-250) == -250, "moved through a missing connection");
    put(graph + 0xb32, uint16_t(0x2000));
    vehicle(d, {190, 0, 196}, north);
    fleetTicks({d});
    expect(!parkingSite(0, 196, -250) && place(-250) == -250, "shifted into an occupied curb");
    position(d, {190, 0, 600});
    fleetTicks({d});
    expect(parkingSite(0, 196, -250) && place(-250) == 30, "overpass blocked the storefront slot");
    put(marker, 3u);
    put(graph + 0x600, 0);
    put(graph + 0x400, 0);
    put(graph + 0x604, 0);
    put(graph + 0x404, 0);
    put(graph + 0x700, std::array<int16_t, 12>{-190, 2125, 0, 60, 2125, 0, 60, -200, 0, -190, -200, 0});
    put(graph + 0xb10, std::array<uint16_t, 2>{0xc001, 0xc002});
    put(graph + 0xb20, std::array<uint16_t, 2>{0x2001, 0x2000});
    put(graph + 0xb30, std::array<uint16_t, 2>{0x6001, 0x6000});
    for (float density : {1.f, 4.f}) {
        options.npcDensity = density;
        centres(0);
        expect(!parkingSite(0) && !parkingSite(7000) && parkingSite(6999) && parkingSite(0, 550),
               "parking near either junction, mid-block or on another level");
        put(marker, 6u);
        expect(!parkingSite(3100), "parked inside an intersection");
        put(marker, 0u);
        expect(parkingSite(0), "blocked a disconnected parking lot");
        put(graph + 0x600, graph + 0xa00);
        put(graph + 0x400, graph + 0xb00);
        expect(!parkingSite(8100) && parkingSite(7800) && !parkingModel(142),
               "missed a corner or used the full street setback for a lot");
        put(graph + 0x600, 0);
        put(graph + 0x400, 0);
        put(marker, 5u);
        expect(parkingSite(8400), "changed non-road parking");
        put(marker, 3u);
        put(graph + 0xb30, uint16_t(0x7fff));
        expect(parkingSite(0), "crossed a missing road link");
        put(graph + 0xb30, uint16_t(0x6001));
        put(marker + 2, uint16_t(1));
        expect(parkingSite(8400), "used an invalid road face");
        put(marker + 2, uint16_t(0));
        expect(parkingSite(6000), "excluded regular parking in the extra limo clearance");
        for (int i = 0; i < 4; ++i)
            expect(!parkingModel(142) && parkingModel(132), "limo at a corner or no fallback to a sedan");
        expect(parkingSite(3200), "blocked a mid-block marker");
        unsigned limos = 0;
        for (int i = 0; i < 8; ++i)
            limos += parkingModel(142);
        expect(limos == 2, "unexpected parked limo selection rate");
    }
    centres(1);
    expect(parkingSite(0) && parkingModel(142), "changed race parking");
    centres(0);
    put(loc + 0x28, 16);
    expect(parkingSite(0) && parkingModel(142), "changed non-parking selection");

    // Two opposing road quads, each split along a diagonal. A parked car
    // must leave the passing driver's 280 cm spacing plus 125 cm to the line.
    put(loc + 0x28, 17);
    put(graph + 0x50c, graph + 0xd00);
    put(graph + 0xd00, std::array<uint8_t, 4>{113, 78, 113, 78});
    put(graph + 0xa00, std::array<uint16_t, 12>{0, 1, 2, 2, 3, 0, 3, 4, 5, 5, 0, 3});
    put(graph + 0xb10, std::array<uint16_t, 4>{0xc001, 0xc002, 0xc003, 0xc004});
    put(graph + 0xb20, std::array<uint16_t, 4>{0x2001, 0x6003, 0x2002, 0x6001});
    put(graph + 0xb30, std::array<uint16_t, 4>{0x6001, 0x6000, 0x6003, 0x6002});
    auto street = [&](int16_t right, int16_t left) {
        put(graph + 0x700, std::array<int16_t, 18>{0, -1000, 196, right, -1000, 196, right, 1000, 196, 0,
                                                   1000, 196, left, 1000, 196, left, -1000, 196});
    };
    auto bay = [&](float x) {
        put(marker + 2, uint16_t(x < 0 ? 6 : 0));
        return parkingSite(0, 196, x);
    };
    for (float density : {1.f, 4.f}) {
        options.npcDensity = density;
        centres(0);
        street(125, -125);
        expect(!bay(374) && bay(375) && !bay(-374) && bay(-375) && scalar(marker + 8) == -375,
               "missed the centre line or failed to preview the curb shift on both sides");
        street(100, -100);
        expect(!bay(320) && parkingSite(0, 700, 320), "narrow street or bridge height");
        put(graph + 0xd03, uint8_t(73));
        expect(bay(320), "treated a same-direction lane boundary as opposing traffic");
        put(graph + 0xd03, uint8_t(78));
        put(graph + 0xb22, uint16_t(0x2000));
        expect(bay(320), "looked through a median into another carriageway");
        put(graph + 0xb22, uint16_t(0x6003));
        street(125, -60);
        expect(!bay(420), "ignored a narrow oncoming lane");
        street(250, -250);
        expect(bay(850), "blocked a wide avenue");
        centres(1);
        expect(bay(320), "changed race parking on a narrow street");
        centres(0);
    }
    street(125, -125);
    put(marker + 0x14, std::array<float, 4>{0, 0, .9998477f, .0174524f});
    expect(bay(385), "rejected a slightly angled sedan with enough room");
    for (int i = 0; i < 4; ++i)
        expect(!parkingModel(142) && parkingModel(132), "ignored the longer overhang of a tilted limo");
    put(marker + 0x14, std::array<float, 4>{0, 0, 1, 0});
    parked(d, -365, 100);
    fleetTicks({d});
    expect(!bay(385), "squeezed opposing drivers between two parked cars");
    position(d, {-415, 100, 0});
    fleetTicks({d});
    expect(bay(385), "blocked two parked cars with room to pass");
    position(d, {-365, 100, 700});
    fleetTicks({d});
    expect(bay(385), "counted parked cars on an overpass");
    position(d, {-365, 1800, 0});
    fleetTicks({d});
    expect(bay(385), "counted distant parking against the same cross-section");
    vehicle(d, {-365, 100, 0}, south);
    fleetTicks({d});
    expect(bay(385), "treated a waiting driver as parked");
    position(d, {410, 100, 0});
    fleetTicks({d});
    expect(!bay(385), "relied on an unavailable shift to the curb");
    put(graph + 0x50c, 0);
    put(loc + 0x28, 3);
    expect(parkingModel(142), "thinned moving limos");
    put(graph + 0x60c, 0);
    put(graph + 0x40c, 0);
    approachParking();

    // A detached, still-flagged driver blocks the lane's original spawn
    // point forever. Match only the driver of a car actually removed.
    options.npcDensity = 1;
    put(driver + 0x24, uint8_t(1));
    put(loc + 0x201, uint8_t(8));
    position(driver, {0, 0, 0});
    auto releaseCar = [&] {
        put(driver + 0x558, a);
        fleetTicks({a});
        put(sp, worldList);
        put(sp + 4, a);
        expect(gate(0x1a93e8) == 0x20ed0, "lost native removal");
        put(driver + 0x558, 0);
    };
    auto keepDriver = [&] {
        put(sp, loc);
        put(sp + 4, driver);
        return gate(0x1a1baa);
    };
    releaseCar();
    position(me, {500, 0, 0});
    expect(keepDriver() == 0x1a8f6a, "removed detached driver near player");
    position(me, {5000, 0, 0});
    expect(keepDriver() == 0x20ed0 && read(sp) == worldList && keepDriver() == 0x1a8f6a,
           "detached driver left at spawn or twice removed");
    releaseCar();
    put(driver + 0x558, b);
    expect(keepDriver() == 0x1a8f6a, "removed a driver that changed cars");
    releaseCar();
    put(driver + 0x584, 0x404);
    expect(keepDriver() == 0x1a8f6a, "removed driver assigned to mission");
}

void testDrivingCadence() {
    Backend cpu;
    for (uint32_t page : {0x689000, 0x949000})
        cpu.map(page, gap, readable | writable);
    ActorFades fades;
    WorldSettings world(fades);
    world.initialize(cpu);
    cpu.seal();
    constexpr uint32_t actor = heap, car = heap + 0x800, fraction = 0x949ab4;
    constexpr float tick = 1.f / 60;
    auto put = [&](uint32_t address, auto v) { cpu.write(address, &v, sizeof v); };
    auto remaining = [&] {
        float v;
        cpu.read(fraction, &v, sizeof v);
        return v;
    };
    put(0x689ea8, actor);
    put(fraction, .0001f);
    world.frame(cpu, {}, true);
    expect(remaining() == .0001f, "changed on-foot timing");
    put(actor + 4 + 0x558, car);
    world.frame(cpu, {}, false);
    expect(remaining() == .0001f, "changed menu timing");
    for (float initial : {.0001f, tick - .0001f}) {
        put(fraction, initial);
        world.frame(cpu, {}, true);
        unsigned steps = 0, elapsed = 0;
        auto run = [&](unsigned ms, bool camera = true) {
            auto phase = remaining() + float(ms) / 1000;
            unsigned n = 0;
            while (phase >= tick) {
                phase -= tick;
                ++n;
            }
            steps += n;
            elapsed += ms;
            put(fraction, phase);
            put(0x949ab0, n);
            expect(world.frame(cpu, {}, camera).physicsSteps == n, "incorrect physics step telemetry");
            expect(remaining() >= 0 && remaining() < tick, "invalid physics accumulator");
            const double drift = steps / 60. + remaining() - initial - elapsed / 1000.;
            expect(std::abs(drift) < .0031, "driving clock drift");
            return n;
        };
        for (unsigned i = 0; i < 300; ++i) {
            expect(run(17) == 1 && run(17) == 1 && run(16) == 1, "60 Hz step jitter");
            expect(run(33) == 2 && run(33) == 2 && run(34) == 2, "30 Hz step jitter");
        }
        expect(run(50) == 3, "lost catch-up after a long frame");
        for (unsigned i = 0; i < 100; ++i)
            run(19);
        run(8, false);
        run(8, false);
        const float before = remaining();
        world.frame(cpu, {}, false);
        expect(before == remaining(), "continued adjusting after leaving the car");
    }
}

void testWorld() {
    Backend cpu;
    for (uint32_t page : {0x5f0000, 0x63e000, 0x649000, 0x688000, 0x689000, 0x949000, 0xa06000})
        cpu.map(page, gap, readable | writable);
    ActorFades fades;
    WorldSettings world(fades);
    world.initialize(cpu);
    cpu.seal();
    constexpr uint32_t sp = stack + 4096, bp = sp + 2048, profile = 0x949a00, params = 0x18001000;
    cpu.set(Reg::ebp, bp);
    auto put = [&](uint32_t address, auto value) { cpu.write(address, &value, sizeof value); };
    auto read = [&](uint32_t address) {
        uint32_t value;
        cpu.read(address, &value, 4);
        return value;
    };
    wire::Enhancements settings{};
    auto call = [&](uint32_t site) {
        cpu.set(Reg::esp, sp);
        const auto stop = cpu.run(site, 10);
        expect(stop.why == Stop::import && stop.pc == external + 4 * gap, "world gate");
        return world.dispatch(cpu, settings);
    };
    put(profile + 12, 45000);
    put(profile + 16, 90000);
    put(0xa06d70, 1);
    put(0xa06d80, 1);
    put(0x5f096c, 2.f);
    expect(call(0x1a8c66) == 0x2025a && read(0x649680) == 0x40000, "profile and collision capacity");
    put(0x688cc0, 100.f);
    put(0x688cf0, 90.f);
    put(bp + 8, heap);
    put(bp - 0x18, 99);
    put(0x689e98, heap + 0x500);
    put(heap + 0x508, heap + 0x600);
    auto centres = [&](unsigned multiplier) {
        put(0x688cc0, 100.f); // rewritten by the game before the gate
        expect(call(0x1a239b) == 0x1a23a1 && read(params) == 6 + 42 * multiplier &&
                   read(0x688cc0) == std::bit_cast<uint32_t>(90.f + 10.f * multiplier),
               "spawn band and budget");
    };
    auto limit = [&](unsigned kind, uint32_t value) {
        put(heap + 0x28, kind);
        cpu.set(Reg::edi, value);
        expect(call(0x803da) == 0x803dd && cpu.reg(Reg::edx) == 99 && cpu.reg(Reg::esp) == sp,
               "spawner register restore");
        return cpu.reg(Reg::edi);
    };
    for (unsigned scale : {1, 4, 3, 2, 1}) {
        settings.drawDistance = float(scale);
        world.frame(cpu, settings);
        expect(read(profile + 12) == 45000 * scale && read(profile + 16) == 90000 * scale &&
                   read(params + 28) == 45000 && read(0xa06d78) == std::bit_cast<uint32_t>(45000.f * scale) &&
                   read(0xa06d88) == std::bit_cast<uint32_t>(90000.f * scale),
               "independent live city distance");
        settings.npcDensity = float(scale);
        centres(scale);
        expect(limit(3, 18) == 18 * scale && limit(17, 10) == 10 * scale && limit(8, 14) == 14 * scale &&
                   limit(8, 5) == 5 * scale && limit(8, 0) == 0 && limit(9, 6) == 6,
               "ambient caps");
    }
    settings.drawDistance = 3;
    world.frame(cpu, settings);
    constexpr auto grid = heap + 0x2000;
    put(sp, grid);
    put(sp + 4, heap + 0x1000);
    put(heap + 0x1000, 500.f);
    put(sp + 8, 135000.f);
    put(sp + 12, 20000.f);
    expect(call(0x135a5a) == 0x5ed73e && read(grid + 0x1a4) == std::bit_cast<uint32_t>(-1.e7f),
           "empty city grid skipped collisions near the origin");
    put(grid + 0x1a4, 500.f);
    put(sp + 8, 45000.f);
    put(sp + 12, 10000.f);
    expect(call(0x135a5a) == 0x5ed73e && read(params + 32) == std::bit_cast<uint32_t>(135000.f) &&
               read(params + 48) == std::bit_cast<uint32_t>(155000.f),
           "old grid bounds after live distance change");
    settings.npcDensity = 4;
    for (auto race : {1, 2, 0}) {
        put(heap + 0x614, race);
        centres(race ? 1 : 4);
        expect(limit(3, 9) == (race ? 9u : 36u), "race did not restore native traffic");
    }
    put(0x63e174, heap + 0x700);
    put(heap + 0x701, uint8_t(3));
    put(bp - 0x410, 1);
    put(bp - 0x41c, 32);
    cpu.set(Reg::eax, 5);
    expect(call(0x81add) == 0x81ae3 && read(bp - 0x418) == 20 && cpu.reg(Reg::eax) == 20,
           "ambient pool expansion");
    put(sp, heap);
    put(heap + 0x50, 0x40000);
    expect(call(0x1bf2a0) == 0x1bf2a5 && cpu.reg(Reg::eax) == UINT32_MAX, "collision proxy capacity");
    put(heap + 0x50, 0x10000);
    expect(call(0x1bf400) == 0x1b9e50, "high proxy index rejected");
    put(heap + 0x24, 1);
    settings.npcDensity = 2;
    expect(call(0x82889) == 0x22cc6 && fades.opacity(heap) == 0, "ambient spawn");
    fades.clear();
    put(sp + 4, heap);
    expect(call(0x1a93e8) == 0x1a93ed && cpu.reg(Reg::eax) == heap, "ambient removal deferred");
    settings.npcDensity = 1;
    world.frame(cpu, settings);
    expect(call(0x1a93e8) == 0x20ed0 && fades.opacity(heap) == 1, "release on disable");
    settings.npcDensity = 2;
    put(heap + 0x180, 0x20000000);
    expect(call(0x1a93e8) == 0x20ed0, "scripted vehicle removal delayed");
}

void testGameFixes() {
    Backend cpu;
    cpu.map(0x94f000, gap, readable | writable);
    cpu.map(0x949000, gap, readable | writable);
    cpu.seal();
    auto put = [&](uint32_t address, uint32_t value) { cpu.write(address, &value, 4); };
    auto get = [&](uint32_t address) {
        uint32_t value{};
        cpu.read(address, &value, 4);
        return value;
    };
    constexpr uint32_t bp = stack + 0x10000, sp = bp - 0x1000;
    auto prepare = [&](uint32_t source) {
        Context c{};
        c.flags = 0x42;
        cpu.restore(c);
        cpu.set(Reg::esp, sp);
        cpu.set(Reg::ebp, bp);
        cpu.set(Reg::esi, source);
    };

    // Run the translated MMSK loop. Only the serialization call is a test sink.
    put(0x94f730, 1);
    put(0x94f6a8, 7);
    constexpr uint32_t masks[] = {1, 2, 4, 8, 16, 32, 3, 0x1f};
    for (uint32_t i = 0; i < 8; ++i)
        put(heap + 4 * i, masks[i]);
    prepare(heap);
    uint32_t pc = 0x98699, records = 0;
    for (unsigned step = 0; step < 100; ++step) {
        auto ptr = cpu.reg(Reg::esp);
        if (pc == 0x35d08 && get(ptr) == 0x986f7)
            break; // next record type
        if (pc == 0x9608e) {
            auto record = get(ptr + 8);
            expect(records < 8 && get(record + 12) == records && get(record + 16) == masks[records],
                   "mission flag record");
            ++records;
            pc = get(ptr);
            cpu.set(Reg::esp, ptr + 4);
            cpu.set(Reg::eax, 1);
        } else
            pc = cpu.run(pc, 2).pc;
    }
    expect(records == 8 && pc == 0x35d08 && get(cpu.reg(Reg::esp)) == 0x986f7, "all eight MMSK words");

    // Stop just before the next unrelated steering call.
    constexpr uint32_t car = heap + 0x1000, table = heap + 0x3000, app = heap + 0x10000;
    put(car, table);
    put(table + 0x11c, external);
    put(car + 0x3e0, 0x3f800000);
    auto tick = [&](uint32_t now, uint32_t dt, bool stop) {
        put(0x949adc, now);
        put(app + 0x17ad8, dt);
        prepare(car);
        cpu.set(Reg::eax, app);
        expect(cpu.run(0x1132b2, 3).pc == external && get(bp - 0x98) == now, "vehicle timer source");
        prepare(car);
        expect(cpu.run(stop ? 0x11339a : 0x1133ad, 3).pc == external, "vehicle timer exit");
        return get(car + 0x180) & 0x60;
    };
    for (uint32_t start : {10000u, UINT32_MAX - 99}) {
        expect(tick(start, 17, true) == 0x60 && get(car + 0x184) == start, "stop stamp");
        expect(tick(start + 16, 16, false) == 0x60, "shorter frame must not release early");
        expect(tick(start + 199, 17, false) == 0x60 && !tick(start + 200, 17, false), "200ms unlock");
    }
}

void testCpuProbe() {
    // The i386 feature probe toggles EFLAGS.ID, tests CPUID.01H:EDX.MMX
    // and restores the original ID bit. Exercise both initial values.
    Backend cpu;
    constexpr uint32_t sp = stack + 4096, result = 0x649fc0, id = 1u << 21;
    cpu.map(result & ~(gap - 1), gap, readable | writable);
    cpu.seal();
    cpu.write(sp, &returned, sizeof returned);
    for (uint32_t initial : {0u, id}) {
        Context state;
        state.flags = initial | 0x8d5;
        cpu.restore(state);
        cpu.set(Reg::esp, sp);
        cpu.set(Reg::ebx, 0x89abcdef);
        const auto exit = cpu.run(0x3465e0, 10);
        cpu.save(state);
        uint32_t detected;
        cpu.read(result, &detected, sizeof detected);
        expect(exit.why == Stop::returnedToHost && cpu.reg(Reg::eax) == 1 && detected == 1,
               "i386 CPUID probe failed to detect MMX on AMD64");
        expect((state.flags & id) == initial && cpu.reg(Reg::esp) == sp + 4 &&
                   cpu.reg(Reg::ebx) == 0x89abcdef,
               "CPUID probe failed to restore ID or caller state");
    }
}

void testStringDirections() {
    Backend cpu;
    cpu.seal();
    constexpr uint32_t src = heap + 64, dst = heap + 128, df = 1u << 10;
    constexpr uint32_t movsd = 0x5a42, stosd = 0x15e2e1, cmpsb = 0x1d3c05;
    const uint32_t words[] = {11, 22, 33};
    cpu.write(src - 4, words, sizeof words);
    for (const auto pc : {movsd, stosd, cmpsb}) {
        for (uint32_t direction : {0u, df}) {
            Context state;
            state.flags = 0x8d5 | direction;
            cpu.restore(state);
            cpu.write(dst - 4, words, sizeof words);
            if (pc != cmpsb)
                cpu.fill(dst - 4, 0, sizeof words);
            cpu.set(Reg::eax, 42);
            cpu.set(Reg::esi, src);
            cpu.set(Reg::edi, dst);
            cpu.set(Reg::ecx, 3);
            // Run one REP iteration per slice, including a resume at the same PC.
            const uint32_t step = pc == cmpsb ? 1 : 4;
            for (unsigned n : {1u, 2u}) {
                const auto stop = cpu.run(pc, 2);
                cpu.save(state);
                const auto offset = direction ? 0u - n * step : n * step;
                expect(stop.why == Stop::budget && stop.pc == pc && cpu.reg(Reg::ecx) == 3 - n &&
                           cpu.reg(Reg::esi) == (pc == stosd ? src : src + offset) &&
                           cpu.reg(Reg::edi) == dst + offset,
                       "REP direction or resume");
                expect((state.flags & (df | 0x8d5)) == (direction | (pc == cmpsb ? 0x44u : 0x8d5u)),
                       "REP flags");
            }
            if (pc != cmpsb) {
                uint32_t out[3];
                cpu.read(dst - 4, out, sizeof out);
                const unsigned neighbor = direction ? 0 : 2;
                expect(out[1] == (pc == movsd ? words[1] : 42u) && out[2 - neighbor] == 0 &&
                           out[neighbor] == (pc == movsd ? words[neighbor] : 42u),
                       "REP wrote the wrong words");
            }
        }
    }
    // Enter at CLD, immediately before MOV ESI,EBX and REPE CMPSB.
    Context backwards;
    backwards.flags = df;
    cpu.restore(backwards);
    cpu.write(dst, words + 1, sizeof(uint32_t));
    cpu.set(Reg::ebx, src);
    cpu.set(Reg::edi, dst);
    cpu.set(Reg::ecx, 2);
    const auto stop = cpu.run(0x1d3c02, 2);
    Context after;
    cpu.save(after);
    expect(stop.pc == cmpsb && !(after.flags & df) && cpu.reg(Reg::esi) == src + 1 &&
               cpu.reg(Reg::edi) == dst + 1,
           "CLD did not restore forward comparison");
}

void testBoundWalk() {
    // Exercise a real hot loop. Each upper endpoint advances the scan by
    // exactly one 12-byte bound, leaving the outstanding count untouched.
    Backend cpu;
    cpu.seal();
    constexpr uint32_t loop = 0x1b8e80, end = heap + 128 * 12;
    cpu.fill(heap, 1, end - heap);
    cpu.set(Reg::eax, 0xfeabcd98);
    cpu.set(Reg::ecx, end);
    cpu.set(Reg::esi, 3);
    uint32_t cursor = end;
    for (uint32_t steps : {0u, 1u, 47u, 80u}) {
        // Entry consumes one tick. Each taken back edge consumes one more.
        const auto stop = cpu.run(loop, steps + 1);
        cursor -= steps * 12;
        Context state;
        cpu.save(state);
        expect(stop.why == Stop::budget && stop.pc == loop && cpu.reg(Reg::ecx) == cursor &&
                   cpu.reg(Reg::eax) == 0xfeabcd98 && cpu.reg(Reg::esi) == 3,
               "collision walk changed cursor or slice length");
        if (steps)
            expect((state.flags & 0x8c5u) == 4, "back edge clobbered TEST flags");
    }
}

void testSweep() {
    Backend cpu;
    cpu.seal();
    constexpr uint32_t count = 128, self = heap, proxies = heap + 0x100, results = heap + 0x1000,
                       bounds = heap + 0x2000, sp = stack + 4096;
    struct Bound {
        uint32_t value, id, crossings;
    };
    std::array<Bound, count * 2> endpoints{};
    for (unsigned i = 0; i < count; ++i) {
        // One long interval forces a walk past many unrelated pairs.
        endpoints[i * 2] = {32 * i, i};
        endpoints[i * 2 + 1] = {i ? 32 * i + 4 * (i % 13) + 1 : 0xfffffffdu, i};
    }
    std::ranges::sort(endpoints, {}, &Bound::value);
    uint32_t live = 0;
    for (auto& b : endpoints) {
        live += b.value & 1 ? -1 : 1;
        b.crossings = live;
    }
    auto put = [&](uint32_t address, uint32_t value) { cpu.write(address, &value, 4); };
    auto get = [&](uint32_t address) {
        uint32_t value;
        cpu.read(address, &value, 4);
        return value;
    };
    cpu.write(bounds, endpoints.data(), sizeof endpoints);
    put(self + 32, proxies);
    put(self + 48, results);
    put(self + 84, 7);
    for (uint32_t axis : {0u, 1u}) {
        auto slot = [&](const Bound& b) { return proxies + b.id * 28 + axis * 4 + (b.value & 1) * 8; };
        for (unsigned i = 0; i < endpoints.size(); ++i)
            put(slot(endpoints[i]), i);
        for (uint32_t low : {0u, 37u, 130u, 2354u, 3874u, 4098u}) {
            const auto high = low + 96;
            const uint32_t args[]{
                returned, self, self + 96, self + 100, low, high, bounds, uint32_t(endpoints.size()), axis};
            cpu.write(sp, args, sizeof args);
            std::array<uint32_t, count> expected{};
            unsigned n = 0;
            auto visit = [&](const Bound& b) {
                if (!(b.value & 1) && b.id % 3)
                    expected[n++] = b.id;
            };
            for (const auto& b : endpoints)
                if (b.value >= low && b.value < high)
                    visit(b);
            for (auto it = endpoints.rbegin(); it != endpoints.rend(); ++it)
                if (it->value < low && !(it->value & 1) && endpoints[get(slot(*it) + 8)].value >= low)
                    visit(*it);
            // Two ticks leave one after entry, forcing the original scalar
            // translation. Larger budgets exercise partial and full scans.
            for (uint32_t budget : {2u, 7u, 63u, 48000u}) {
                put(self + 52, 0);
                cpu.fill(results, 0xff, count * 4);
                for (uint32_t i = 0; i < count; ++i) {
                    put(proxies + i * 28 + 16, 0);
                    put(proxies + i * 28 + 20, 6 + i % 3);
                }
                cpu.set(Reg::esp, sp);
                auto exit = cpu.run(0x1b8d50, budget);
                for (int k = 0; k < 1024 && exit.why == Stop::budget; ++k)
                    exit = cpu.run(exit.pc, budget);
                expect(exit.why == Stop::returnedToHost && get(self + 52) == n,
                       "sweep result count or slice resume");
                for (unsigned i = 0; i < n; ++i)
                    expect(get(results + i * 4) == expected[i], "sweep result order");
                for (unsigned i = 0; i < count; ++i) {
                    const auto base = proxies + i * 28;
                    const bool hit = endpoints[get(base + axis * 4)].value < high &&
                                     endpoints[get(base + axis * 4 + 8)].value >= low;
                    expect(get(base + 16) == (hit ? (i % 3 ? 2u : 1u) : 0u) &&
                               get(base + 20) == (hit && !(i % 3) ? 7u : 6 + i % 3),
                           "sweep proxy stamp or overlap count");
                }
            }
        }
        // A slice can stop at an upper endpoint. Even after skipping it,
        // EAX and EDI must describe the last lower endpoint that missed.
        for (unsigned steps : {3u, 32u, 67u, 112u}) {
            cpu.restore({});
            put(sp + 8, self);
            put(sp + 36, axis);
            cpu.set(Reg::ebp, sp);
            cpu.set(Reg::ebx, uint32_t(endpoints.size() - 1));
            cpu.set(Reg::ecx, bounds + sizeof(endpoints) - sizeof(Bound));
            cpu.set(Reg::esi, 1);
            const auto exit = cpu.run(0x1b8e80, steps + 1);
            const unsigned next = unsigned(endpoints.size()) - 1 - steps;
            auto last = next;
            while (endpoints[last].value & 1)
                ++last;
            const auto id = endpoints[last].id;
            expect(exit.why == Stop::budget && exit.pc == 0x1b8e80 && cpu.reg(Reg::edi) == id &&
                       cpu.reg(Reg::eax) == proxies + id * 28 && cpu.reg(Reg::edx) == axis &&
                       cpu.reg(Reg::ecx) == bounds + next * sizeof(Bound) && cpu.reg(Reg::esi) == 1,
                   "skipped bound changed the resumable scan state");
        }
        // Compare the two tail repairs at each type of scheduler exit.
        // Stop before the enclosing insert/remove code consumes the results.
        for (bool insert : {false, true}) {
            auto repair = [&](unsigned steps, bool scalar) {
                cpu.restore({});
                cpu.fill(proxies, 0xff, count * 28);
                put(sp - 60, axis);
                put(sp - (insert ? 72 : 44), uint32_t(endpoints.size()));
                cpu.set(Reg::ebp, sp);
                cpu.set(Reg::edi, self);
                cpu.set(insert ? Reg::ecx : Reg::edx, bounds + 4);
                uint32_t pc = insert ? 0x1ba00f : 0x1b9cff;
                for (unsigned i = 0; i < (scalar ? steps : 1); ++i) {
                    const auto exit = cpu.run(pc, scalar ? 2 : steps + 1);
                    expect(exit.why == Stop::budget, "repair exceeded slice");
                    pc = exit.pc;
                }
                Context state;
                cpu.save(state);
                return state;
            };
            for (unsigned steps : {2u, 5u, 64u, 127u, 201u, 254u}) {
                const auto ref = repair(steps, true);
                std::array<uint32_t, count * 7> before{}, after{};
                cpu.read(proxies, before.data(), sizeof before);
                const auto actual = repair(steps, false);
                cpu.read(proxies, after.data(), sizeof after);
                expect(before == after && ref.pc == actual.pc && std::ranges::equal(ref.regs, actual.regs) &&
                           (ref.flags & 0x8c5) == (actual.flags & 0x8c5),
                       "endpoint repair changed proxy indices or scheduler state");
            }
        }
    }
}

void testMinimapAndSprint() {
    Backend cpu;
    cpu.seal();
    constexpr uint32_t sp = stack + 4096, bp = sp + 2048;
    auto put = [&](uint32_t address, auto value) { cpu.write(address, &value, sizeof value); };
    auto byte = [&](uint32_t address) {
        uint8_t value;
        cpu.read(address, &value, 1);
        return value;
    };

    // Execute the minimap's marker loop up to the position query (or the
    // next iteration). The local flag is later passed to the projection.
    constexpr uint32_t node = heap, marker = heap + 256, kinds = heap + 512, table = heap + 1024;
    put(node, node);
    put(node + 8, marker);
    put(marker, table);
    put(marker + 0x10, 1u);
    put(marker + 0x24, uint8_t{7});
    put(table + 0x5c, external);
    put(bp - 0xa0, kinds);
    put(bp - 0xa8, 0u);
    for (unsigned kind = 0; kind <= 0x19; ++kind) {
        put(kinds + 7, uint8_t(kind));
        put(bp - 0x8c, uint8_t{0xff});
        cpu.set(Reg::esp, sp);
        cpu.set(Reg::ebp, bp);
        cpu.set(Reg::esi, node);
        const auto stop = cpu.run(0x46790, 3);
        if (kind == 0x16)
            expect(stop.why == Stop::budget && stop.pc == 0x46790 && byte(bp - 0x8c) == 0xff,
                   "travel markers should still skip minimap projection");
        else
            expect(stop.why == Stop::import && stop.pc == external &&
                       byte(bp - 0x8c) == uint8_t(kind == 0x15),
                   "only shops should gain inside-only minimap projection");
    }

    // Run both halves of sprint with a nonempty firearm slot. Supply the
    // inventory in place of the virtual getter and run the real weapon test.
    constexpr uint32_t control = heap + 2048, actor = heap + 4096, inventory = heap + 8192;
    put(control + 0x34, actor);
    put(control + 0x48, 5u);
    put(actor, table);
    put(table + 0x148, external);
    put(inventory + 4, inventory + 256);
    put(inventory + 256 + 0x38, 5u);
    put(sp + 28, returned);
    for (const bool down : {true, false}) {
        cpu.set(Reg::esp, sp);
        cpu.set(Reg::ebp, bp);
        cpu.set(Reg::esi, control);
        const auto query = cpu.run(down ? 0x11e241 : 0x11e286, 4);
        expect(query.why == Stop::import && query.pc == external && byte(actor + 0x666) == uint8_t(down),
               "sprint state did not follow the key");
        cpu.set(Reg::esp, sp);
        cpu.set(Reg::eax, inventory);
        const auto stop = cpu.run(down ? 0x11e259 : 0x11e29e, 32);
        expect(stop.why == Stop::returnedToHost && cpu.reg(Reg::esp) == sp + 32 && cpu.reg(Reg::eax) == 1,
               "armed sprint must return without forcing a weapon change");
    }
}

void testVehicleLook() {
    using namespace std::chrono;
    using Point = std::array<float, 3>;
    Backend cpu;
    cpu.map(0x689000, gap, readable | writable);
    cpu.seal();
    MouseCamera camera;
    constexpr uint32_t sp = stack + 2048, manager = heap, view = heap + 256, vehicle = heap + 512,
                       player = heap + 1024;
    auto put = [&](uint32_t where, auto value) { cpu.write(where, &value, sizeof value); };
    auto eye = [&] {
        Point p{};
        cpu.read(view + 8, &p, sizeof p);
        return p;
    };
    put(0x689ea8, player);
    put(player + 4 + 0x558, vehicle);
    put(manager + 8, view);
    put(view, 0x64f568u);
    put(view + 4, vehicle);
    put(view + 0x5c, 1);
    // Run the translated calls bracketing orbit. Move the car between
    // frames and supply the eye that the guest's mouse orbit produced.
    Point target{0, 0, 100}, chase{800, 0, 150};
    auto frame = [&](int ms, Point mouseEye = {}, bool active = true, bool scripted = false) {
        auto gate = [&](uint32_t site, uint32_t self) {
            put(sp, self);
            cpu.set(Reg::esp, sp);
            const auto stop = cpu.run(site, 10);
            expect(stop.why == Stop::import && stop.pc == external + 2 * gap, "vehicle camera gate");
            return camera.dispatch(cpu, active, steady_clock::time_point{} + milliseconds(ms));
        };
        camera.beginFrame(active);
        put(manager + 0x24, uint32_t(mouseEye != Point{}) | (uint32_t(scripted) << 16));
        put(view + 0x14, target);
        put(view + 8, chase);
        expect(gate(0x446cf, manager) == 0x443f0, "vehicle orbit target");
        const auto start = eye();
        if (mouseEye != Point{})
            put(view + 8, mouseEye);
        expect(gate(0x447d1, view) == 0x40f00 && eye() == chase, "vehicle follow state was overwritten");
        return start;
    };
    expect(frame(0) == chase && frame(100, {0, 800, 300}) == chase, "unsolicited vehicle look");
    target = {100, 200, 300};
    chase = {900, 200, 350};
    const Point held{100, 1000, 500};
    expect(frame(116) == held && frame(3099, {-700, 200, 500}) == held, "early vehicle recenter");
    const Point rear{-700, 200, 500};
    expect(frame(3100) == rear && frame(6098) == rear && frame(6099) == rear, "mouse did not renew hold");
    const auto halfway = frame(6399);
    expect(std::abs(halfway[0] - 100) < .01f && std::abs(std::abs(halfway[1] - 200) - 800) < .01f &&
               halfway[2] == 425,
           "vehicle camera passed through the car during return");
    expect(frame(6416, held) == halfway && frame(9415) == held && frame(10016) == chase,
           "new motion did not interrupt return or stationary car failed to recenter");
    frame(11000, held);
    expect(frame(11030, {}, true, true) == chase && frame(11060) == chase, "scripted camera inherited look");
    frame(12000, held);
    camera.beginFrame(false);
    expect(frame(12030) == chase, "input reset retained vehicle look");
    frame(13000, held);
    put(view + 4, vehicle + 16);
    put(player + 4 + 0x558, vehicle + 16);
    expect(frame(13030) == chase, "vehicle change inherited look");
}

void testPlayback() {
    Backend cpu;
    cpu.seal();
    constexpr uint32_t sp = stack + 2048;
    cpu.set(Reg::esp, sp);
    const auto notice = cpu.run(0x1b81ef, 2);
    expect(notice.why == Stop::import && notice.pc == external + 3 * gap && cpu.reg(Reg::esp) == sp,
           "notice must sample display time without changing the stack");
    for (unsigned elapsed : {2000u, 2999u, 3000u}) {
        cpu.set(Reg::esp, sp);
        cpu.set(Reg::ebx, elapsed);
        const auto stop = cpu.run(0x1b81f7, 2);
        uint32_t resume;
        cpu.read(sp - 4, &resume, 4);
        expect(stop.why == Stop::budget && stop.pc == 0x15c808 &&
                   resume == (elapsed < 3000 ? 0x1b821fu : 0x1b8244u),
               "content notice timer");
    }
    cpu.set(Reg::esp, sp);
    const auto load = cpu.run(0x1b5950, 10);
    expect(load.why == Stop::import && load.pc == external + gap && cpu.reg(Reg::esp) == sp,
           "loading continuation must not push another return address");

    // Opposite signs take the path around the diagnostic log call. Stop at
    // the manager lookup and check both axes before the virtual mouse method.
    for (int x : {-1392, 1392}) {
        cpu.set(Reg::esp, sp);
        cpu.set(Reg::esi, uint32_t(x));
        cpu.set(Reg::edi, uint32_t(-x));
        const auto stop = cpu.run(0x11ce32, 2);
        expect(stop.why == Stop::budget && stop.pc == 0x4547e && cpu.reg(Reg::esi) == uint32_t(x) &&
                   cpu.reg(Reg::edi) == uint32_t(-x),
               "large mouse movement must reach the camera intact");
    }

    MouseCamera camera;
    constexpr uint32_t manager = heap, actor = heap + 256, origin = heap + 512;
    auto put = [&](uint32_t address, auto value) { cpu.write(address, &value, 4); };
    auto scalar = [&](uint32_t address) {
        float value;
        cpu.read(address, &value, 4);
        return value;
    };
    auto dispatch = [&](uint32_t site, bool active) {
        cpu.set(Reg::esp, sp);
        const auto stop = cpu.run(site, 10);
        expect(stop.why == Stop::import && stop.pc == external + 2 * gap, "camera gate");
        return camera.dispatch(cpu, active);
    };
    cpu.set(Reg::esi, manager);
    cpu.set(Reg::ecx, 0x123456);
    for (auto site : {0x11d8ddu, 0x11da8bu, 0x11dc00u, 0x11dd50u}) {
        for (auto keys : {0x00010001u, 0x01000001u, 0x00010100u, 0x01000100u, 1u, 0x01000000u}) {
            put(manager + 0x54, keys);
            put(sp, actor);
            put(sp + 4, .125f);
            put(sp + 8, .5f);
            const auto target = dispatch(site, true);
            uint32_t resume{};
            cpu.read(sp - 4, &resume, 4);
            expect(target == 0x123456 && resume == site + 2 && scalar(sp + 8) == .5f,
                   "on-foot movement changed target, return or speed");
            const float angle = scalar(sp + 4);
            if ((keys & 0xffff) && (keys >> 16))
                expect(std::abs(std::cos(angle) - (keys & 1 ? .707107f : -.707107f)) < .00001f &&
                           std::abs(std::sin(angle) - (keys & 0x10000 ? .707107f : -.707107f)) < .00001f,
                       "wrong diagonal heading");
            else
                expect(angle == .125f, "single-axis movement changed");
        }
    }
    // A diagonal step shifts both the eye and the target. Keep the previous
    // horizontal direction while the current animation supplies height/radius.
    put(manager + 0x54, 0x00010001u);
    put(sp, actor);
    dispatch(0x11dd50, true);
    constexpr uint32_t onFoot = heap + 640, eye = heap + 768;
    put(onFoot + 4, actor);
    put(onFoot + 8, 10.f);
    put(onFoot + 12, 30.f);
    put(onFoot + 0x14, 10.f);
    put(onFoot + 0x18, 10.f);
    put(origin, 200.f);
    put(origin + 4, 10.f);
    put(eye, 188.f);
    put(eye + 4, 26.f);
    put(eye + 8, 7.f);
    put(sp, onFoot);
    put(sp + 4, eye);
    cpu.set(Reg::ebx, origin);
    expect(dispatch(0x41ec5, false) == 0x40e50 && scalar(eye) == 188.f, "scripted follow changed");
    expect(dispatch(0x41ec5, true) == 0x40e50 && scalar(eye) == 200.f && scalar(eye + 4) == 30.f &&
               scalar(eye + 8) == 7.f,
           "strafe rotated the follow camera");
    cpu.set(Reg::edi, manager);
    cpu.set(Reg::ebx, 0x413c0);
    put(manager + 0x24, 1u);
    put(onFoot + 0x34, 2.f);
    put(onFoot + 0x38, 0.f);
    dispatch(0x4462d, true);
    cpu.set(Reg::edi, onFoot);
    expect(dispatch(0x416e4, true) == 0x416eb && cpu.reg(Reg::esp) == sp && scalar(onFoot + 0x34) == 2.f,
           "strafe swallowed mouse yaw");
    expect(dispatch(0x416e4, false) == 0x416eb && scalar(onFoot + 0x34) == 0.f, "inactive yaw restriction");
    camera = {};
    cpu.set(Reg::edi, manager);
    cpu.set(Reg::ebx, 0x413c0);
    for (auto rate : {300.f, -300.f}) {
        put(sp, actor);
        put(sp + 4, .03f);
        put(sp + 8, origin);
        put(sp + 12, 500.f);
        put(sp + 24, 80.f);
        put(sp + 28, 45.f);
        put(actor + 16, 250.f);
        put(actor + 0x38, rate);
        put(manager + 0x24, 0u);
        expect(dispatch(0x4462d, true) == 0x413c0 && scalar(sp + 4) == .03f, "non-mouse timing");
        put(manager + 0x24, 1u);
        expect(dispatch(0x4462d, false) == 0x413c0 && scalar(sp + 4) == .03f, "inactive camera");
        expect(dispatch(0x4462d, true) == 0x413c0 && scalar(sp + 4) == 1.f / 60, "mouse timing");
        const float angle = std::acos(.5f) + scalar(actor + 0x38) * scalar(sp + 4);
        const float degrees = angle * 180 / std::numbers::pi_v<float>;
        expect(degrees >= 45 && degrees <= 80 && std::abs(degrees - (rate > 0 ? 80 : 45)) < .01f,
               "vertical flick reaches the original angle stop");
        expect(std::abs(scalar(sp + 12) * std::sin(angle) - 500 * std::sqrt(.75f)) < .01f,
               "vertical flick keeps the horizontal distance");
        put(sp, manager);
        put(sp + 8, .1f);
        expect(dispatch(0x44714, true) == 0x43da4 && !scalar(sp + 8), "immediate eye");
        put(sp + 8, .1f);
        expect(dispatch(0x44753, true) == 0x43c48 && !scalar(sp + 8), "immediate target");
        put(sp + 8, .1f);
        expect(dispatch(0x44714, true) == 0x43da4 && scalar(sp + 8) == .1f, "restore normal follow");
    }
}

void test() {
    Backend cpu;
    constexpr uint32_t ro = 0x1000, sp = stack + 2048;
    cpu.map(ro, 4096, readable);
    const char a[] = "Test", b[] = "test!";
    cpu.write(ro, a, sizeof a);
    cpu.write(heap, b, sizeof b);
    reject([&] { cpu.map(ro, 4096, readable); }, "mapping");
    cpu.seal();
    reject([&] { cpu.fill(ro, 0, 1); }, "write");
    reject([&] { cpu.move(heap, stack + stackSize - 1, 2); }, "read");
    char tmp[6]{};
    expect(!cpu.tryRead(0x100000000ull + heap, tmp, 1), "wrapped pointer");
    expect(!cpu.tryRead(0xfffffffdu, tmp, 4), "read past guest end");
    expect(cpu.run(returned, 10).why == Stop::returnedToHost, "return gate");
    expect(cpu.run(external + gap, 10).why == Stop::import, "import");
    cpu.set(Reg::esp, sp);
    const auto reset = cpu.run(0x283ce, 10);
    uint32_t resume = 0;
    cpu.read(sp - 4, &resume, sizeof resume);
    expect(reset.why == Stop::import && reset.pc == external && resume == 0x283d3 &&
               cpu.reg(Reg::esp) == sp - 4,
           "menu input reset preserves original return PC");
    cpu.set(Reg::esp, 0);
    reject([&] { cpu.run(heap, 10); }, "untranslated");
    reject([&] { cpu.run(ro, 10); }, "untranslated");
    reject([&] { cpu.run(external + 1, 10); }, "untranslated");

    cpu.set(Reg::esi, 0x1234);
    cpu.set(Reg::edi, 0x5678);
    Context saved;
    cpu.save(saved);
    // Dispatch across a branch without leaking its comparisons into guest
    // flags. The budget exit also preserves all 32 bits of EAX.
    for (uint32_t flags : {0u, 0x8d5u, 0x800u, 0x95u, 0x841u}) {
        Context input = saved;
        input.flags = flags;
        cpu.restore(input);
        cpu.set(Reg::eax, 0x1234abcd);
        expect(cpu.run(compareFn, 1).why == Stop::budget, "budget exit");
        Context after;
        cpu.save(after);
        expect((after.flags & 0x8d5u) == flags && cpu.reg(Reg::eax) == 0x1234abcd,
               "dispatch clobbered arithmetic flags or EAX");
    }
    cpu.restore(saved);
    MEMORY_BASIC_INFORMATION info{};
    expect(VirtualQuery(saved.base + ro, &info, sizeof info) && info.Protect == PAGE_READONLY,
           "read-only page");
    expect(VirtualQuery(saved.base + heap, &info, sizeof info) && info.Protect == PAGE_READWRITE,
           "non-executable heap");
    auto call = [&](uint32_t fn, uint32_t x, uint32_t y, uint32_t n) {
        const uint32_t args[]{returned, x, y, n};
        cpu.write(sp, args, sizeof args);
        cpu.set(Reg::esp, sp);
        expect(cpu.run(fn, 12).why == Stop::returnedToHost && cpu.reg(Reg::esp) == sp + 4, "cdecl return");
        return cpu.reg(Reg::eax);
    };
    expect(call(compareFn, ro, heap, 0) == uint32_t('T' - 't'), "strcmp");
    expect(call(compareFn + 64, 0, 0, 0) == 0, "zero bound");
    expect(call(compareFn + 128, ro, heap, 0) == uint32_t(-'!'), "strcasecmp");
    expect(call(compareFn + 192, ro, heap, 4) == 0, "strncasecmp");
    expect(call(copyFn, heap + 16, ro, sizeof a) == heap + 16, "memcpy");
    cpu.read(heap + 16, tmp, sizeof a);
    expect(!std::memcmp(tmp, a, sizeof a) && cpu.reg(Reg::esi) == 0x1234 && cpu.reg(Reg::edi) == 0x5678,
           "copy and nonvolatile registers");
    const uint32_t stream[]{0x74616467, 42};
    cpu.write(heap, stream, sizeof stream);
    expect(call(tellFn, heap, 0, 0) == 42 && call(tellFn, ro, 0, 0) == UINT32_MAX, "file cookie");
    cpu.restore(saved);
    expect(!cpu.reg(Reg::eax) && !cpu.reg(Reg::esp), "context restore");
    const uint32_t args[]{returned, 0, 0, 0, 0x80000000u}; // +0, -0
    cpu.write(sp, args, sizeof args);
    for (auto fn : {minFn, minFn + 64}) {
        cpu.restore(saved);
        cpu.set(Reg::esp, sp);
        const auto stopped = cpu.run(fn, 1);
        expect(stopped.why == Stop::budget && stopped.pc == fn && cpu.reg(Reg::esp) == sp, "resumable gate");
        expect(cpu.run(stopped.pc, 12).why == Stop::returnedToHost, "x87 call");
        Context result;
        cpu.save(result);
        // FXSAVE stores logical ST(0) at byte 32 of the save area.
        expect((result.fx[2] & 255) != 0 && (result.fx[10] & 0xffff) == (fn == minFn ? 0x8000u : 0u),
               "x87 signed zero");
    }
    // Native access violations must stop the current run and identify the gate.
    reject([&] { call(tellFn, 0, 0, 0); }, "AOT fault");
    // The i386 prologue at 0x3210 deliberately falls through to UD2.
    cpu.set(Reg::esp, sp);
    reject([&] { cpu.run(0x3210, 10); }, "AOT fault 0xc000001d pc=0x3213");
}
} // namespace
int main() {
    try {
        test();
        testPlayback();
        testVehicleLook();
        testCpuProbe();
        testStringDirections();
        testBoundWalk();
        testSweep();
        testMinimapAndSprint();
        testGameFixes();
        testWorld();
        testDrivingCadence();
        testTraffic();
        testGlyphs();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
