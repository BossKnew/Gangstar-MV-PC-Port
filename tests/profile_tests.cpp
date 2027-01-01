#include "mac/session_files.hpp"
#include "ipc/user_data.hpp"
#include <cstdio>
#include <fstream>

namespace fs = std::filesystem;
namespace {
void check(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
struct TemporaryProfile {
    fs::path dir = win::executableDirectory() / (L"gmv-test-" + std::to_wstring(GetCurrentProcessId()) +
                                                 L"-" + std::to_wstring(GetTickCount64()));
    TemporaryProfile() { check(fs::create_directory(dir), "test directory"); }
    ~TemporaryProfile() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
void test() {
    const auto player = win::executableDirectory();
    const auto launcher = player.parent_path().parent_path();
    const auto root = fs::is_regular_file(launcher / L"CMakeLists.txt") ? launcher : player;
    check(win::settingsDirectory() == root / L"UserData", "portable data directory");
    TemporaryProfile temp;
    const auto& dir = temp.dir;
    const auto game = dir / L"port";
    const auto bin = game / L"out/Release";
    const auto local = dir / L"GangstarMV.app";
    const auto beside = bin / L"GangstarMV.app";
    const auto saved = dir / L"自选目录/GangstarMV.app";
    auto candidate = [](const fs::path& path) {
        fs::create_directories(path / L"Contents/MacOS");
        std::ofstream(path / L"Contents/MacOS/GangstarMV") << "fixture";
    };
    check(win::findBundle({}, bin, game).empty(), "missing bundle should prompt");
    candidate(local);
    check(win::findBundle(saved, bin, game) == local, "recover from moved bundle in source layout");
    candidate(beside);
    check(win::findBundle({}, bin, game) == beside, "portable bundle beside executable");
    candidate(saved);
    check(win::findBundle(saved, bin, game) == saved, "prefer selected bundle");
    mac::SessionFiles first(dir);
    const auto initial = input::defaultDisplay(mac::SessionFiles::primaryHeight());
    const wire::Graphics preset{wire::AntiAliasing::msaa, 16, 1, wire::Off, 1, wire::Off, 2, 60,
                                {1, 1, 1, 2, 2, 1, 1, 1}};
    check(!first.save.exists && !first.preferences.exists && first.display == initial &&
              first.graphics == preset && preset.valid(),
          "fresh profile defaults");
    constexpr std::array modes{wire::Display{1280, 720}, wire::Display{1920, 1080}, wire::Display{2560, 1440},
                               wire::Display{3840, 2160}};
    check(input::resolutions == modes, "video menu order");
    check(mac::SessionFiles::loadDisplay(dir, 0) == modes[0] &&
              mac::SessionFiles::loadDisplay(dir, 1439) == modes[0] &&
              mac::SessionFiles::loadDisplay(dir, 1440) == modes[2] &&
              mac::SessionFiles::loadDisplay(dir, 2160) == modes[2],
          "monitor height cutoff");
    mac::DatStream stream{};
    check(!first.save.open("wb"), "create save");
    first.save.reserveWrite(stream, 1)[0] = 17;
    check(!mac::SessionFiles(dir).save.exists, "uncommitted save visible");
    first.close(first.save);
    stream = {};
    check(!first.preferences.open("wb"), "create preferences");
    first.preferences.reserveWrite(stream, 1)[0] = 4;
    first.close(first.preferences);
    const wire::Display video{1920, 1080, 1}, removed{1280, 768, 1};
    first.rememberDisplay(video);
    first.rememberDisplay({0, 0, 9});
    first.rememberDisplay(removed);
    check(mac::SessionFiles::loadDisplay(dir, 1080) == video &&
              mac::SessionFiles::loadDisplay(dir, 2160) == video,
          "supported saved mode must override automatic selection");
    const wire::Graphics graphics{wire::AntiAliasing::msaa, 16, 0};
    first.rememberGraphics(graphics);
    first.rememberGraphics({wire::AntiAliasing::msaa, 3, 0});
    mac::SessionFiles second(dir);
    check(second.graphics == graphics, "graphics settings did not persist");
    const wire::Graphics off{wire::AntiAliasing::off, wire::Graphics::afOff, 1};
    second.rememberGraphics(off);
    check(mac::SessionFiles(dir).graphics == off, "disabled AA and AF did not persist");
    const wire::Graphics smaa{wire::AntiAliasing::smaa, 8, 1};
    second.rememberGraphics(smaa);
    check(mac::SessionFiles(dir).graphics == smaa, "SMAA did not persist");
    const wire::Graphics fsr{wire::AntiAliasing::msaa, 8, 1, 1, 2};
    second.rememberGraphics(fsr);
    check(mac::SessionFiles(dir).graphics == fsr && fsr.activeAA() == wire::AntiAliasing::off &&
              fsr.samples() == 1,
          "FSR quality or dormant AA lost");
    const wire::Graphics combo{wire::AntiAliasing::smaa, 4, 1, wire::FSR, 1, wire::XeSS, 4};
    second.rememberGraphics(combo);
    check(mac::SessionFiles(dir).graphics == combo && combo.activeAA() == wire::AntiAliasing::off,
          "quality, generation method or multiplier lost");
    auto capped = combo;
    capped.fpsLimit = 30;
    second.rememberGraphics(capped);
    check(mac::SessionFiles(dir).graphics == capped, "frame limit did not persist");
    auto enhanced = capped;
    enhanced.enhancements = {1, 1, 1, 2.f, 4.f, 1};
    second.rememberGraphics(enhanced);
    check(mac::SessionFiles(dir).graphics == enhanced, "enhancement choices did not persist");
    const auto previous = enhanced;
    enhanced.enhancements.ssao = 1;
    for (unsigned mask : {1u, 2u, 3u}) {
        auto old = enhanced, expected = enhanced;
        if (mask & 1) {
            old.sr = 2;
            expected.sr = wire::Off;
        }
        if (mask & 2) {
            old.fg = 2;
            expected.fg = wire::Off;
            expected.multiplier = 2;
        }
        std::ofstream(dir / L"graphics.bin", std::ios::binary)
            .write(reinterpret_cast<const char*>(&old), sizeof old);
        check(mac::SessionFiles(dir).graphics == expected, "retired provider migration changed unrelated settings");
    }
    second.rememberGraphics(enhanced);
    check(mac::SessionFiles(dir).graphics == enhanced, "SSAO and Bloom did not persist together");
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&enhanced), 60);
    check(mac::SessionFiles(dir).graphics == enhanced, "60-byte graphics migration changed lighting");
    enhanced.enhancements.dayNightLighting = 1;
    second.rememberGraphics(enhanced);
    check(mac::SessionFiles(dir).graphics == enhanced, "day and night lighting switch");
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&enhanced), 68);
    check(mac::SessionFiles(dir).graphics == enhanced, "68-byte graphics migration changed world settings");
    for (unsigned sun : {0u, 1u})
        for (unsigned night : {0u, 1u}) {
            auto old = enhanced;
            old.enhancements.dayNightLighting = sun;
            old.enhancements.legacyNightLights = night;
            auto expected = enhanced;
            expected.enhancements.dayNightLighting = sun || night;
            for (const auto size : {68u, 76u, 80u}) {
                std::ofstream(dir / L"graphics.bin", std::ios::binary)
                    .write(reinterpret_cast<const char*>(&old), size);
                const auto restored = mac::SessionFiles(dir).graphics;
                check(restored == expected && restored.enhancements.npcFade() &&
                          restored.enhancements.extendedSea(),
                      "legacy lighting or automatic world effects lost");
            }
        }
    auto original = enhanced;
    original.enhancements.npcDensity = original.enhancements.drawDistance = 1;
    auto oldWorld = original;
    oldWorld.enhancements.legacyNpcFade = oldWorld.enhancements.legacyExtendedSea = 1;
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&oldWorld), sizeof oldWorld);
    const auto nativeWorld = mac::SessionFiles(dir).graphics;
    check(nativeWorld == original && !nativeWorld.enhancements.npcFade() &&
              !nativeWorld.enhancements.extendedSea(),
          "legacy switches overrode Original");
    auto migrated = mac::SessionFiles(dir);
    migrated.rememberGraphics(enhanced);
    check(mac::SessionFiles(dir).graphics == enhanced, "linked effects did not survive a restart");
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&enhanced), 76);
    check(mac::SessionFiles(dir).graphics == enhanced, "76-byte graphics migration changed settings");
    for (unsigned oldSwitch : {0u, 1u}) {
        auto old = enhanced;
        old.enhancements.reserved = oldSwitch;
        std::ofstream(dir / L"graphics.bin", std::ios::binary)
            .write(reinterpret_cast<const char*>(&old), sizeof old);
        check(mac::SessionFiles(dir).graphics == enhanced, "retired A2C changed saved settings");
    }
    auto retiredMode = enhanced;
    retiredMode.aa = static_cast<wire::AntiAliasing>(0);
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&retiredMode), sizeof retiredMode);
    check(mac::SessionFiles(dir).graphics == enhanced,
          "legacy AA should select SMAA and retain enhancements");
    retiredMode.anisotropy = 16;
    retiredMode.vsync = 0;
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&retiredMode), 12);
    check(mac::SessionFiles(dir).graphics == wire::Graphics{wire::AntiAliasing::smaa, 16, 0},
          "legacy AA failed on a short profile");
    auto legacy = enhanced;
    legacy.quality = 0;
    legacy.enhancements.npcDensity = 1.5f;
    legacy.enhancements.drawDistance = 3.5f;
    auto native = enhanced;
    native.sr = wire::Off;
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&legacy), sizeof(legacy));
    check(mac::SessionFiles(dir).graphics == native, "legacy native output and half steps");
    legacy.enhancements.npcDensity = 0;
    native.enhancements.npcDensity = 1;
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&legacy), sizeof(legacy));
    check(mac::SessionFiles(dir).graphics == native, "retired NPC option");
    mac::SessionFiles(dir).rememberGraphics(enhanced);
    auto malformed = enhanced;
    malformed.enhancements.fog = 2;
    second.rememberGraphics(malformed);
    check(mac::SessionFiles(dir).graphics == enhanced, "invalid graphics toggle was saved");
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&enhanced), 56);
    check(mac::SessionFiles(dir).graphics == previous, "56-byte graphics migration lost Bloom or enabled SSAO");
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&enhanced), 32);
    check(mac::SessionFiles(dir).graphics == capped, "32-byte graphics migration");
    std::ofstream(dir / L"graphics.bin", std::ios::binary).write(reinterpret_cast<const char*>(&capped), 28);
    check(mac::SessionFiles(dir).graphics == combo, "28-byte graphics migration");
    for (unsigned q = 0; q <= 4; ++q) {
        wire::Graphics old = fsr;
        old.quality = q;
        std::ofstream(dir / L"graphics.bin", std::ios::binary).write(reinterpret_cast<const char*>(&old), 20);
        auto restored = mac::SessionFiles(dir).graphics;
        check(restored.sr == (q ? wire::FSR : wire::Off) && restored.quality == std::clamp(q, 1u, 3u) &&
                  restored.aa == old.aa && !restored.fg && restored.multiplier == 2,
              "20-byte graphics migration");
    }
    std::ofstream(dir / L"graphics.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&graphics), 12);
    check(mac::SessionFiles(dir).graphics == graphics, "legacy graphics settings lost");
    check(second.display == video && second.save.bytes == std::vector<uint8_t>{17} &&
              second.preferences.bytes == std::vector<uint8_t>{4},
          "reopen profile");
    stream = {};
    check(!second.save.open("wb"), "overwrite");
    second.save.reserveWrite(stream, 1)[0] = 42;
    check(mac::SessionFiles(dir).save.bytes[0] == 17, "overwrite truncated old data");
    second.close(second.save);
    check(!second.save.open("a+b"), "append");
    second.save.reserveWrite(stream, 1)[0] = 23;
    second.close(second.save);
    check(!second.save.open("wb") && second.save.reserveWrite(stream, UINT64_MAX).empty(), "oversize");
    second.close(second.save);
    check(mac::SessionFiles(dir).save.bytes == std::vector<uint8_t>{42, 23}, "failed write replaced save");
    std::ofstream(dir / L"display.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(&removed), sizeof removed);
    check(mac::SessionFiles::loadDisplay(dir, 1080) == wire::Display{1280, 720, 1} &&
              mac::SessionFiles::loadDisplay(dir, 1440) == wire::Display{2560, 1440, 1},
          "retired mode should retain fullscreen");
    std::ofstream(dir / L"display.bin", std::ios::binary) << "broken";
    std::ofstream(dir / L"graphics.bin", std::ios::binary) << "broken";
    mac::SessionFiles third(dir);
    check(third.graphics == preset, "invalid graphics settings");
    check(third.display == initial, "invalid video mode");
    third.remove(third.save);
    mac::SessionFiles fourth(dir);
    check(!fourth.save.exists && fourth.preferences.bytes[0] == 4, "remove targeted save only");
    mac::SessionFiles ephemeral;
    check(!ephemeral.preferences.exists && !ephemeral.save.exists, "temporary session read profile");
}
} // namespace

int main() {
    try {
        test();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
