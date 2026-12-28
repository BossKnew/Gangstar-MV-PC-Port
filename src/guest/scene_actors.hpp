#pragma once
#include "ipc/wire.hpp"
#include "guest/actor_fades.hpp"
#include <algorithm>
#include <unordered_map>

namespace guest {
// City sectors use signed byte normals. The distant pass uses floats.
// Both have world-space vertices. Baked night atlases disable lighting.
struct CitySun {
    using Light = std::array<float, 4>;
    Light ambient{}, diffuse{}, direction{};

    bool valid() const {
        if (direction[3] != 0 || ambient[3] != 1 || diffuse[3] != 1)
            return false;
        float length2 = 0;
        for (unsigned i = 0; i < 3; ++i) {
            // Before dawn LIGHT0's red diffuse coefficient reaches 1.067.
            // Only the sum after applying the normal is limited to white.
            if (!(ambient[i] >= 0 && ambient[i] <= 1 && diffuse[i] >= 0 && std::isfinite(diffuse[i])))
                return false;
            length2 += direction[i] * direction[i];
        }
        return std::abs(length2 - 1.f) < .01f;
    }
    CitySun cutoutLight() const {
        // Upright leaf cards can face LIGHT0 head-on even at the horizon.
        // Fade direct light with elevation, especially across the 03:00
        // switch to the still below-horizon sun. Leave ambient intact.
        auto light = *this;
        const float elevation = std::clamp(direction[2], 0.f, 1.f);
        for (unsigned i = 0; i < 3; ++i)
            light.diffuse[i] *= elevation;
        return light;
    }
    uint32_t modulate(uint32_t color, float sun, float amount) const {
        uint32_t result = color & 0xff000000;
        for (unsigned i = 0; i < 3; ++i) {
            const float light = std::min(1.f, ambient[i] + diffuse[i] * sun);
            const float channel = float((color >> (8 * i)) & 255);
            result |= uint32_t(channel * (1.f + amount * (light - 1.f)) + .5f) << (8 * i);
        }
        return result;
    }
    uint32_t shade(uint32_t color, const std::array<int8_t, 3>& n, float amount) const {
        const float dot = n[0] * direction[0] + n[1] * direction[1] + n[2] * direction[2];
        return modulate(color, std::clamp(dot / 127.f, 0.f, 1.f), amount);
    }
    uint32_t shadeFloat(uint32_t color, const std::array<float, 3>& n, float amount) const {
        const float dot = n[0] * direction[0] + n[1] * direction[1] + n[2] * direction[2];
        return modulate(color, std::isfinite(dot) ? std::clamp(dot, 0.f, 1.f) : 0.f, amount);
    }

    // The animated beach strip repeats along U and spans one band in V.
    // Its ends are separate rigid meshes. Neither their local Z nor the
    // texture handle is stable across sectors. Exclude sea tiles and FX.
    static bool shoreFoam(const wire::UiBatch& b) {
        if (b.layer != wire::Layer::scene || b.mode != 4 || b.blend || b.depthWrite || b.depthFunc != 4 ||
            b.alphaFunc || !(b.writeMask & 7) || b.reflector != wire::Reflector::none ||
            b.caster != wire::Caster::none || b.format != wire::ImageFormat::bc3 || b.w != 256 ||
            b.h != 256 || b.repeat != 3 || b.vertexCount < 3 || b.vertexCount > b.vertices.size())
            return false;
        // Check the span, not the animated UV offset.
        float uMin = b.vertices[0].u, uMax = uMin, vMin = b.vertices[0].v, vMax = vMin;
        for (unsigned i = 1; i < b.vertexCount; ++i) {
            const auto& v = b.vertices[i];
            uMin = std::min(uMin, v.u);
            uMax = std::max(uMax, v.u);
            vMin = std::min(vMin, v.v);
            vMax = std::max(vMax, v.v);
        }
        return uMax - uMin > 1.f && vMax - vMin >= .5f && vMax - vMin <= 1.25f;
    }
    uint32_t shadeFoam(uint32_t color, float amount) const {
        // One upward normal keeps adjoining strips continuous. Retain a
        // little white in the crests without driving night bloom.
        return modulate(color, std::max(0.f, direction[2]), .82f * amount);
    }
};

// Read-only observations of the Mac 1.0.0 world. No guest pointers leave this
// class. Rebuild at the first perspective draw, after the simulation step.
class SceneActors {
    struct Owner {
        wire::Caster kind;
        uint32_t object;
        bool submitted = false;
    };
    std::unordered_map<uint32_t, Owner> owners;
    std::unordered_map<uint32_t, uint32_t> contacts;
    uint32_t manager = 0;
    bool ready = false;
    float night = -1;

    template <typename T = uint32_t, class Memory>
    static T read(const Memory& memory, uint32_t base, uint32_t index = 0) {
        T value{};
        if (!base || !memory.tryRead(uint64_t(base) + index, &value, sizeof value))
            return {};
        return value;
    }
    template <class Memory> void add(const Memory& memory, uint32_t object, wire::Caster kind) {
        const auto root = read(memory, object, 0x10);
        if (!root)
            return;
        if (!manager)
            manager = read(memory, root, 0xfc);
        owners.emplace(root, Owner{kind, object});
        const auto shadow = read(memory, object, kind == wire::Caster::person ? 0x2f0 : 0x270);
        if (shadow && shadow != root)
            contacts.emplace(shadow, root);
    }
    template <class Memory> void collect(const Memory& memory) {
        ready = true;
        const auto world = read(memory, 0x68551c), categories = read(memory, 0x63e174);
        if (!world || !categories)
            return;
        // On foot the protagonist is not a pedestrian in the world lists.
        // The player singleton embeds the character at +4 (Mac 1.0.0).
        const uint32_t player = read(memory, 0x689ea8);
        if (player && player <= UINT32_MAX - 4)
            add(memory, player + 4, wire::Caster::person);
        // World lists, category table and scene graph layout as identified
        // by the PC port 1.0.3. Use parent links instead of copying subtrees.
        for (auto offset : {0x418u, 0x424u, 0x430u}) {
            uint32_t object = read(memory, world, offset + 4);
            for (unsigned n = 0; object && n < 8192; ++n) {
                const auto type = read<uint8_t>(memory, object, 0x24);
                const auto kind = read<uint8_t>(memory, categories, type);
                if (kind == 8 || kind == 3 || kind == 4)
                    add(memory, object, kind == 8 ? wire::Caster::person : wire::Caster::vehicle);
                const auto next = read(memory, object, 0xc);
                if (next == object)
                    break;
                object = next;
            }
        }
    }

  public:
    ActorFades fades;
    void clear() {
        owners.clear();
        contacts.clear();
        manager = 0;
        ready = false;
        night = -1;
    }
    template <class Memory> static uint32_t clockMs(const Memory& memory) {
        const int64_t ms = read<int64_t>(memory, 0x68a108) % 86400000;
        return uint32_t(ms < 0 ? ms + 86400000 : ms);
    }

    // Mac 1.0.0 sky tracker (0x143520/0x143552). Read the parent's
    // translation as a direction, independent of the camera's position.
    template <class Memory> static void sky(const Memory& memory, wire::SceneCamera& camera) {
        camera.celestial = {};
        for (auto slot : {0x949a60u, 0x949a64u}) {
            const auto dummy = read(memory, read(memory, slot), 0xd8);
            const float x = read<float>(memory, dummy, 0x40), y = read<float>(memory, dummy, 0x44);
            const float z = read<float>(memory, dummy, 0x48);
            const auto length = std::sqrt(x * x + y * y + z * z);
            if (z > 0 && length >= 1 && std::isfinite(length)) {
                camera.celestial = {x / length, y / length, z / length, slot == 0x949a60 ? 1.f : -1.f};
                return;
            }
        }
    }

    static float nightAmount(uint32_t ms) {
        const auto t = std::clamp((std::abs(float(ms) / 3600000 - 12) - 5.75f) / 1.5f, 0.f, 1.f);
        return t * t * (3 - 2 * t);
    }
    template <class Memory> float nightWeight(const Memory& memory) {
        if (night < 0)
            night = nightAmount(clockMs(memory));
        return night;
    }

    // Return the weight for LIGHT0 on lit geometry. Keep it separate from
    // the shader's window mask, which would make lane markings glow.
    template <class Memory> float city(const Memory& memory, wire::UiBatch& batch, bool lit = false) {
        if (!nightWeight(memory) || batch.mode != 4 || batch.reflector != wire::Reflector::none ||
            batch.caster != wire::Caster::none)
            return 0;
        // Leaves and railings use LESS instead of the road's LEQUAL. Do
        // not broaden the lamp/window rules or re-light baked cutouts.
        if (batch.depthFunc != 4 && !(lit && batch.depthFunc == 2 && batch.coverageCandidate()))
            return 0;
        const bool facade = batch.blend == 1 && batch.depthWrite;
        const bool lamp = batch.blend == 3 && !batch.depthWrite;
        if ((!facade && !lamp) || (!(lit && facade) && (batch.alphaFunc || batch.w < 256)))
            return 0;
        // Only static city sectors. The objective column uses the same
        // additive blend as street lamps, but is a separate scene node.
        if (!ready)
            collect(memory);
        if (read(memory, read(memory, manager, 0x9c)) != 0x656b7c)
            return 0;
        if (lit && facade)
            return night;
        batch.cityLight = lamp ? wire::CityLight::lamp : wire::CityLight::facade;
        batch.night = night;
        return 0;
    }

    // Suppress only a known contact decal once the owner's solid geometry
    // actually reached this frame. Leave guest visibility and texture state intact.
    template <class Memory>
    bool classify(const Memory& memory, wire::UiBatch& batch, bool indexedWithNormals, bool shadows = true) {
        if (!ready)
            collect(memory);
        auto node = read(memory, manager, 0x9c);
        // Mac 1.0.0 also parents objectives, sprites and FX to actors. Only a
        // skinned body or a rigid vehicle part on the actual rig can cast.
        // The opaque blue arrow shares the rigid mesh class but has no normals.
        constexpr uint32_t skinned = 0x669cbc, rigid = 0x6648bc, pivot = 0x668ffc, rig = 0x668a5c;
        const auto mesh = indexedWithNormals ? read(memory, node) : 0;
        bool solid = batch.mode == 4 && batch.blend == 1 && batch.depthWrite && batch.depthFunc == 4 &&
                     !batch.alphaFunc && (batch.writeMask & 7) && (mesh == skinned || mesh == rigid);
        for (unsigned n = 0; node && n < 18; ++n) {
            if (const auto it = contacts.find(node); it != contacts.end()) {
                auto owner = owners.find(it->second);
                if (owner == owners.end())
                    return false;
                batch.opacity = fades.opacity(owner->second.object);
                return shadows && owner->second.submitted && !batch.depthWrite;
            }
            if (auto it = owners.find(node); it != owners.end()) {
                const bool body = mesh == skinned && n == 2;
                const bool part =
                    mesh == rigid && it->second.kind == wire::Caster::vehicle && n >= 2 && n <= 4;
                batch.opacity = fades.opacity(it->second.object);
                if (shadows && solid && (body || part) && read(memory, node) == rig) {
                    batch.caster = it->second.kind;
                    it->second.submitted = true;
                }
                break;
            }
            if (n && solid && read(memory, node) != pivot)
                solid = false;
            node = read(memory, node, 0xd8);
        }
        return false;
    }
};
} // namespace guest
