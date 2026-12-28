#pragma once
#include "aot/backend.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

namespace guest {
// The 1.0.0 camera manager calls orbit once, then sets up two interpolators.
// Leave the original virtual methods in charge of rotation and camera modes.
class MouseCamera {
    using Clock = std::chrono::steady_clock;
    uint32_t directManager = 0, diagonalActor = 0;
    // The game treats a relative distance as an angular velocity. Use its
    // nominal tick for mouse motion so the same sweep turns the same angle.
    static constexpr float tick = 1.f / 60;

    struct Point {
        float x, y, z;
        Point operator-(Point p) const { return {x - p.x, y - p.y, z - p.z}; }
        Point operator+(Point p) const { return {x + p.x, y + p.y, z + p.z}; }
    };
    struct VehicleLook {
        uint32_t camera = 0, vehicle = 0;
        Point followEye{}, held{}, displayed{};
        Clock::time_point returnAt{};
        bool mouse = false;
        float turn = 0;

        // Keep the eye on an arc around the moving target. Blending eye
        // positions directly would pass through the car on a rearward look.
        Point returning(Point follow, float t) {
            const float yaw = std::atan2(held.y, held.x);
            const float delta = std::atan2(follow.y, follow.x) - yaw;
            // Stay on the same arc if the car turns across +/-pi.
            turn += std::remainder(delta - turn, 2 * std::numbers::pi_v<float>);
            const float weight = t * t * (3 - 2 * t);
            const float radius =
                std::lerp(std::hypot(held.x, held.y), std::hypot(follow.x, follow.y), weight);
            const float angle = yaw + weight * turn;
            return {radius * std::cos(angle), radius * std::sin(angle), std::lerp(held.z, follow.z, weight)};
        }
    } drive;

    template <typename T = uint32_t> static T read(const Backend& cpu, uint32_t address) {
        T value;
        cpu.read(address, &value, sizeof value);
        return value;
    }
    void vehicleOrbit(Backend& cpu, uint32_t manager, bool active, Clock::time_point now) {
        const bool mouse = read<uint8_t>(cpu, manager + 0x24) != 0;
        if (!mouse && !drive.camera)
            return;
        const auto camera = read(cpu, manager + 8);
        // Mac 1.0.0 vehicle camera (orbit 0x42726). Exclude scripted
        // transitions and alternate views, including the reverse camera.
        if (!active || !camera || read<uint8_t>(cpu, manager + 0x26) || read(cpu, camera) != 0x64f568 ||
            read<int32_t>(cpu, camera + 0x5c) <= 0) {
            drive = {};
            return;
        }
        const auto vehicle = read(cpu, camera + 4), player = read(cpu, 0x689ea8);
        if (!vehicle || !player || read(cpu, player + 4 + 0x558) != vehicle) {
            drive = {};
            return;
        }
        constexpr auto duration = std::chrono::milliseconds(600);
        if (drive.camera != camera || drive.vehicle != vehicle || now >= drive.returnAt + duration)
            drive = {};
        if (!drive.camera && !mouse)
            return;

        // 0x43220 has already computed this frame's normal chase position.
        // Reapply the last manual direction *before* the game builds its
        // pitch axis, so successive mouse samples don't fight the chase.
        drive.followEye = read<Point>(cpu, camera + 8);
        if (drive.camera) {
            const auto target = read<Point>(cpu, camera + 0x14);
            // A new input takes over from the last displayed angle, even
            // partway through a return. Do not advance the return first.
            if (!mouse && now > drive.returnAt) {
                const float t = std::chrono::duration<float>(now - drive.returnAt) / duration;
                drive.displayed = drive.returning(drive.followEye - target, t);
            }
            const auto eye = target + drive.displayed;
            cpu.write(camera + 8, &eye, sizeof eye);
        }
        drive.mouse = mouse;
        if (mouse) {
            drive.camera = camera;
            drive.vehicle = vehicle;
            drive.returnAt = now + std::chrono::seconds(3);
            drive.turn = 0;
        }
    }
    static void follow(Backend& cpu, uint32_t camera, uint32_t eye, uint32_t target) {
        // Moving the target sideways rotates the game's old-eye -> new-target
        // vector every tick. Carry the last mouse heading along with the
        // character, retaining the new follow distance and vertical motion.
        const float dx = read<float>(cpu, camera + 8) - read<float>(cpu, camera + 0x14);
        const float dy = read<float>(cpu, camera + 12) - read<float>(cpu, camera + 0x18);
        const float x = read<float>(cpu, target), y = read<float>(cpu, target + 4);
        const float before = std::hypot(dx, dy);
        const float after = std::hypot(read<float>(cpu, eye) - x, read<float>(cpu, eye + 4) - y);
        if (before > 1 && after > 1 && std::isfinite(before) && std::isfinite(after)) {
            const float position[]{x + dx * (after / before), y + dy * (after / before)};
            cpu.write(eye, position, sizeof position);
        }
    }
    static void pitch(Backend& cpu, uint32_t sp, uint32_t camera, uint32_t orbit) {
        // Both orbit methods discard the entire vertical input if it crosses
        // a stop. Shorten just that component to the remaining travel.
        const bool onFoot = orbit == 0x413c0;
        if (!onFoot && orbit != 0x42726)
            return;
        const auto speed = camera + (onFoot ? 0x38 : 0x54);
        const float rate = read<float>(cpu, speed);
        if (!rate)
            return;
        const float radius = read<float>(cpu, sp + 16);
        const float height = read<float>(cpu, camera + 16) - read<float>(cpu, read(cpu, sp + 12) + 8);
        constexpr float radians = std::numbers::pi_v<float> / 180;
        // Stay just inside the guest's single-precision angle comparisons.
        const float low = read<float>(cpu, sp + 32) * radians + 0.00005f;
        const float high = read<float>(cpu, sp + 28) * radians - 0.00005f;
        if (!(radius > std::abs(height) && low > 0 && low < high && high < std::numbers::pi_v<float>))
            return;
        const float angle = std::acos(height / radius);
        const float delta = std::clamp(rate * tick, std::min(0.f, low - angle), std::max(0.f, high - angle));
        const float bounded = delta / tick;
        cpu.write(speed, &bounded, sizeof bounded);
        if (onFoot && delta) {
            // The walking camera restores its horizontal distance every tick.
            // Keep it constant through the turn to avoid a second, radial move.
            const float distance = radius * std::sin(angle) / std::sin(angle + delta);
            cpu.write(sp + 16, &distance, sizeof distance);
        }
    }

  public:
    void beginFrame(bool active) {
        directManager = diagonalActor = 0;
        if (!active)
            drive = {};
    }
    uint32_t dispatch(Backend& cpu, bool active, Clock::time_point now = Clock::now()) {
        const auto sp = cpu.reg(Reg::esp);
        const auto self = read(cpu, sp + 4);
        const auto resume = read(cpu, sp);
        if (resume == 0x11d8df || resume == 0x11da8d || resume == 0x11dc02 || resume == 0x11dd52) {
            // Each held key reaches the same virtual move method. Give both
            // axes one camera-relative heading, regardless of event order.
            const auto keys = read<uint32_t>(cpu, cpu.reg(Reg::esi) + 0x54);
            const int forward = int(keys & 255) - int((keys >> 8) & 255);
            const int left = int((keys >> 16) & 255) - int(keys >> 24);
            diagonalActor = forward && left ? self : 0;
            if (diagonalActor) {
                float angle = std::atan2(float(left), float(forward));
                if (angle < 0)
                    angle += 2 * std::numbers::pi_v<float>;
                cpu.write(sp + 8, &angle, sizeof angle);
            }
            return cpu.reg(Reg::ecx);
        }
        if (resume == 0x41eca) {
            if (active && diagonalActor && read(cpu, self + 4) == diagonalActor)
                follow(cpu, self, read(cpu, sp + 8), cpu.reg(Reg::ebx));
            return 0x40e50;
        }
        if (resume == 0x416eb) {
            const auto camera = cpu.reg(Reg::edi);
            if (!active || !directManager || !diagonalActor || read(cpu, camera + 4) != diagonalActor) {
                constexpr float zero = 0;
                cpu.write(camera + 0x34, &zero, sizeof zero);
            }
            cpu.set(Reg::esp, sp + 4);
            return resume;
        }
        if (resume == 0x446d4) {
            vehicleOrbit(cpu, self, active, now);
            return 0x443f0;
        }
        if (resume == 0x447d6) {
            // The manager copied the displayed eye for interpolation and
            // ground clearance. Let next frame's chase continue undisturbed.
            if (drive.camera && self == drive.camera) {
                if (drive.mouse)
                    drive.displayed = drive.held = read<Point>(cpu, self + 8) - read<Point>(cpu, self + 0x14);
                cpu.write(self + 8, &drive.followEye, sizeof drive.followEye);
            }
            return 0x40f00;
        }
        if (resume == 0x4462f) {
            directManager = 0;
            const auto orbit = cpu.reg(Reg::ebx);
            const auto manager = cpu.reg(Reg::edi);
            // The relative mouse event sets +0x24. The manager clears it
            // immediately after this call. +0x26 is a scripted transition.
            if (active && read<uint8_t>(cpu, manager + 0x24) && !read<uint8_t>(cpu, manager + 0x26)) {
                directManager = manager;
                cpu.write(sp + 8, &tick, sizeof tick);
                pitch(cpu, sp, self, orbit);
            }
            return orbit;
        }
        if (resume != 0x44719 && resume != 0x44758)
            throw std::runtime_error("unexpected camera call");
        if (directManager && self == directManager) {
            // Zero duration selects the game's existing immediate path for
            // both eye and target. Other frames retain normal follow motion.
            constexpr float immediate = 0;
            cpu.write(sp + 12, &immediate, sizeof immediate);
            if (resume == 0x44758)
                directManager = 0;
        }
        return resume == 0x44719 ? 0x43da4 : 0x43c48;
    }
};
} // namespace guest
