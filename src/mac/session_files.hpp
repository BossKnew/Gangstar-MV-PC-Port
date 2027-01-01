#pragma once
#include "mac/dat.hpp"
#include "input/video.hpp"
#include <cstring>
#include <vector>

namespace mac {
// Guest paths only select these two buffers. No guest-controlled path is
// ever passed through to Windows or allowed to name a DAT file.
struct SessionFile {
    static constexpr size_t limit = 1024 * 1024;
    std::vector<uint8_t> bytes;
    uint32_t token = 0;
    bool exists = false, append = false, writable = false, dirty = false, failed = false;

    // Return the guest errno on failure. One active stream per file ensures
    // that resizing the storage cannot invalidate another stream's view.
    unsigned open(std::string_view mode) {
        const bool read = mode == "r" || mode == "rb" || mode == "r+b" || mode == "rb+";
        const bool add = mode == "a+b" || mode == "ab+" || mode == "ab";
        if (!read && !add && mode != "wb" && mode != "wb+" && mode != "w+b")
            return 22;
        if (token)
            return 16;
        if (read && !exists)
            return 2;
        dirty = !read && (!add || !exists);
        failed = false;
        if (!read && !add)
            bytes.clear();
        exists = true;
        append = add;
        writable = mode != "r" && mode != "rb";
        return 0;
    }

    std::span<uint8_t> reserveWrite(DatStream& stream, uint64_t count) {
        // In a+b, seeking moves the read cursor but writes always append.
        const size_t start = append ? bytes.size() : stream.pos;
        if (!writable || !count || start > limit || count > limit - start) {
            failed = true;
            return {};
        }
        dirty = true;
        stream.pos = static_cast<uint32_t>(start + count);
        if (stream.pos > bytes.size())
            bytes.resize(stream.pos);
        stream.bytes = bytes;
        return std::span(bytes).subspan(start, static_cast<size_t>(count));
    }
};

struct SessionFiles {
    SessionFile preferences, save;
    wire::Display display{};
    wire::Graphics graphics = input::defaultGraphics;

  private:
    std::filesystem::path directory;
    std::filesystem::path path(const SessionFile& file) const {
        return directory / (&file == &save ? L"Gangstar2.sav" : L"Gangstar2.preferences");
    }
    static void load(const std::filesystem::path& name, SessionFile& file) {
        win::Handle in(CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (in.get() == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND)
            return;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(in.checked("Open player data"), &size))
            win::fail("Player data size");
        if (size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) > SessionFile::limit)
            throw std::runtime_error("Player data exceeds the 1 MiB limit");
        file.bytes.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        if (size.LowPart &&
            (!ReadFile(in.get(), file.bytes.data(), size.LowPart, &got, nullptr) || got != size.LowPart))
            throw std::runtime_error("Incomplete player data read");
        file.exists = !file.bytes.empty();
    }
    // Do not truncate the previous on-disk file while the guest constructs
    // a new one. Publish a complete stream by renaming on the same volume.
    static void replace(const std::filesystem::path& name, const void* data, DWORD size) {
        auto tmp = name;
        tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) +
               L".tmp";
        struct Pending {
            const std::filesystem::path& name;
            bool created = false;
            ~Pending() {
                if (created)
                    DeleteFileW(name.c_str());
            }
        } pending{tmp};
        {
            win::Handle out(CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr));
            out.checked("Create temporary player data");
            pending.created = true;
            DWORD written = 0;
            if ((size && (!WriteFile(out.get(), data, size, &written, nullptr) || written != size)) ||
                !FlushFileBuffers(out.get()))
                throw std::runtime_error("Failed to write player data, previous file retained");
        }
        if (!MoveFileExW(tmp.c_str(), name.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            win::fail("Commit player data");
        pending.created = false;
    }

  public:
    // Only the interactive player supplies a directory. Probes and scripted
    // runs always start fresh and cannot touch a player's progress.
    explicit SessionFiles(const std::filesystem::path& dir = {}) : directory(dir) {
        if (!directory.empty())
            std::filesystem::create_directories(directory);
        display = loadDisplay(directory);
        if (directory.empty())
            return;
        load(path(save), save);
        load(path(preferences), preferences);
        graphics = loadOptions(directory / L"graphics.bin", input::defaultGraphics);
    }
    template <class T> static T loadOptions(const std::filesystem::path& path, T fallback) {
        SessionFile mode;
        load(path, mode);
        // Older files are complete prefixes. Missing fields retain their defaults.
        const bool legacy =
            std::is_same_v<T, wire::Graphics> && mode.bytes.size() == offsetof(wire::Graphics, sr);
        const bool fsrOnly =
            std::is_same_v<T, wire::Graphics> && mode.bytes.size() == offsetof(wire::Graphics, fg);
        const bool beforeLimit =
            std::is_same_v<T, wire::Graphics> && mode.bytes.size() == offsetof(wire::Graphics, fpsLimit);
        const bool beforeEnhancements =
            std::is_same_v<T, wire::Graphics> && mode.bytes.size() == offsetof(wire::Graphics, enhancements);
        const bool beforeSsao =
            std::is_same_v<T, wire::Graphics> &&
            mode.bytes.size() == offsetof(wire::Graphics, enhancements) + offsetof(wire::Enhancements, ssao);
        const bool beforeSky = std::is_same_v<T, wire::Graphics> &&
                               mode.bytes.size() == offsetof(wire::Graphics, enhancements) +
                                                        offsetof(wire::Enhancements, dayNightLighting);
        const bool beforeWorld = std::is_same_v<T, wire::Graphics> &&
                                 mode.bytes.size() == offsetof(wire::Graphics, enhancements) +
                                                          offsetof(wire::Enhancements, legacyNpcFade);
        const bool beforeCoverage = std::is_same_v<T, wire::Graphics> &&
                                    mode.bytes.size() == offsetof(wire::Graphics, enhancements) +
                                                             offsetof(wire::Enhancements, reserved);
        if (legacy || fsrOnly || beforeLimit || beforeEnhancements || beforeSsao || beforeSky ||
            beforeWorld || beforeCoverage || mode.bytes.size() == sizeof(T)) {
            T restored{};
            std::memcpy(&restored, mode.bytes.data(), mode.bytes.size());
            if constexpr (std::is_same_v<T, wire::Graphics>) {
                if (static_cast<uint32_t>(restored.aa) == 0)
                    restored.aa = wire::AntiAliasing::smaa;
                if (fsrOnly) {
                    if (restored.sr > wire::FSR || restored.quality > 4)
                        return fallback;
                    // Retired Native AA maps to native output, Ultra Performance to Performance.
                    if (!restored.quality)
                        restored.sr = wire::Off;
                    restored.quality = std::clamp(restored.quality, 1u, 3u);
                } else if (!restored.quality && restored.sr <= wire::XeSS) {
                    // Quality OFF used to bypass the selected provider.
                    restored.sr = wire::Off;
                    restored.quality = 1;
                }
                // Only migrate the retired selection. In particular, preserve
                // the dormant native AA mode, quality and the other provider.
                if (restored.sr == 2)
                    restored.sr = wire::Off;
                if (restored.fg == 2) {
                    restored.fg = wire::Off;
                    restored.multiplier = 2;
                }
                auto& extra = restored.enhancements;
                if (extra.legacyNightLights > 1 || extra.legacyNpcFade > 1 || extra.legacyExtendedSea > 1 ||
                    extra.reserved > 1)
                    return fallback;
                // Keep lighting if either half was enabled. The multipliers and MSAA
                // now determine fade, extended sea and alpha to coverage.
                extra.dayNightLighting |= extra.legacyNightLights;
                extra.legacyNightLights = extra.legacyNpcFade = extra.legacyExtendedSea = extra.reserved = 0;
                if (extra.npcDensity == 0 || extra.npcDensity == .5f)
                    extra.npcDensity = 1;
                for (float* scale : {&extra.npcDensity, &extra.drawDistance})
                    if (*scale == 1.5f || *scale == 2.5f || *scale == 3.5f)
                        *scale += .5f;
            }
            if (restored.valid())
                return restored;
        }
        return fallback;
    }
    static uint32_t primaryHeight() {
        DEVMODEW mode{};
        mode.dmSize = sizeof mode;
        return EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) ? mode.dmPelsHeight : 0;
    }
    static wire::Display loadDisplay(const std::filesystem::path& directory,
                                     uint32_t height = primaryHeight()) {
        auto fallback = input::defaultDisplay(height);
        if (directory.empty())
            return fallback;
        const auto saved = loadOptions(directory / L"display.bin", fallback);
        if (input::selectable(saved))
            return saved;
        fallback.fullscreen = saved.fullscreen;
        return fallback;
    }
    void rememberGraphics(wire::Graphics mode) {
        if (directory.empty() || !mode.valid() || mode == graphics)
            return;
        auto stored = mode;
        auto& extra = stored.enhancements;
        extra.legacyNightLights = extra.dayNightLighting;
        extra.legacyNpcFade = extra.npcFade();
        extra.legacyExtendedSea = extra.extendedSea();
        replace(directory / L"graphics.bin", &stored, sizeof stored);
        graphics = mode;
    }
    void rememberDisplay(wire::Display mode) {
        if (directory.empty() || !mode.valid() || !input::selectable(mode) || mode == display)
            return;
        replace(directory / L"display.bin", &mode, sizeof mode);
        display = mode;
    }
    void close(SessionFile& file) {
        if (!directory.empty() && file.dirty && !file.failed)
            replace(path(file), file.bytes.data(), static_cast<DWORD>(file.bytes.size()));
        file.token = 0;
        file.dirty = false;
    }
    void remove(SessionFile& file) {
        if (!directory.empty() && !DeleteFileW(path(file).c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
            win::fail("Remove player data");
        file = {};
    }
    SessionFile* find(std::string_view path) {
        if (path == "/User/Library/GangstarMV/Gangstar2.preferences")
            return &preferences;
        if (path == "/User/Library/GangstarMV/Gangstar2.sav")
            return &save;
        return nullptr;
    }
    SessionFile* find(uint32_t token) {
        if (token && preferences.token == token)
            return &preferences;
        if (token && save.token == token)
            return &save;
        return nullptr;
    }
};
} // namespace mac
